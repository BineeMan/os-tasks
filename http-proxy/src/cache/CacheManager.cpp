// src/cache/CacheManager.cpp
#include "cache/CacheManager.hpp"

#include "core/Logger.hpp"

#include <algorithm>

namespace proxy::cache {
    CacheManager::CacheManager(size_t initial_size, size_t max_size, std::chrono::seconds ttl)
        : initial_size_(initial_size),
          max_size_(max_size),
          ttl_(ttl),
          allocated_capacity_(initial_size) {
    }

    CacheManager::LookupResult CacheManager::acquireOrCreate(const std::string& url) {
        const auto now = CacheEntry::Clock::now();

        std::lock_guard lock(mutex_);
        auto it = cache_entries_.find(url);
        if (it != cache_entries_.end()) {
            auto& node = it->second;
            if (node.cache_data->isReusableForNewReader(now)) {
                node.cache_data->addReader();
                // Move to front of LRU
                lru_list_.splice(lru_list_.begin(), lru_list_, node.lru_it);
                core::Logger::instance().debug("Cache HIT / Singleflight join", -1, url);
                return LookupResult{.cache_data = node.cache_data, .is_leader = false};
            }

            // Entry expired or failed -> remove from map so a fresh fetch starts.
            // Existing active readers keep their shared_ptr<CacheEntry> safely.
            lru_list_.erase(node.lru_it);
            cache_entries_.erase(it);
        }

        auto entry = std::make_shared<CacheEntry>(
            url,
            max_size_,
            ttl_,
            [this](ssize_t delta) { onEntryBytesDelta(delta); },
            [this](const std::string& u, CacheEntry* raw) { invalidateEntry(u, raw); });

        entry->addReader();

        lru_list_.push_front(url);
        cache_entries_.emplace(url, MapNode{entry, lru_list_.begin()});

        core::Logger::instance().debug("Cache MISS -> starting upstream fetch", -1, url);
        return LookupResult{std::move(entry), true};
    }

    void CacheManager::invalidateEntry(const std::string& url, CacheEntry* target) {
        std::lock_guard lock(mutex_);
        auto it = cache_entries_.find(url);
        if (it != cache_entries_.end() && it->second.cache_data.get() == target) {
            lru_list_.erase(it->second.lru_it);
            cache_entries_.erase(it);
        }
    }

    void CacheManager::onEntryBytesDelta(ssize_t delta) {
        if (delta == 0) {
            return;
        }

        size_t current_used = 0;
        if (delta > 0) {
            current_used = used_bytes_.fetch_add(static_cast<size_t>(delta), std::memory_order_acq_rel) +
                           static_cast<size_t>(delta);
        } else {
            const size_t dec = static_cast<size_t>(-delta);
            size_t prev = used_bytes_.load(std::memory_order_acquire);
            while (true) {
                size_t next = (prev >= dec) ? (prev - dec) : 0;
                if (used_bytes_.compare_exchange_weak(prev, next, std::memory_order_acq_rel)) {
                    current_used = next;
                    break;
                }
            }
        }

        if (current_used > allocated_capacity_.load(std::memory_order_acquire)) {
            notifyGcWorker();
        }
    }

    void CacheManager::notifyGcWorker() {
        {
            std::lock_guard lock(gc_mutex_);
            gc_wakeup_flag_ = true;
        }
        gc_condition_variable_.notify_one();
    }

    void CacheManager::waitForGcTrigger(std::unique_lock<std::mutex>& lock, std::chrono::milliseconds timeout) {
        gc_condition_variable_.wait_for(lock, timeout, [this]() { return gc_wakeup_flag_; });
        gc_wakeup_flag_ = false;
    }

    std::chrono::milliseconds CacheManager::timeUntilNextMaintenance() const {
        // Periodic check interval bounded by TTL so expired entries are reclaimed promptly
        const auto half_ttl = std::chrono::duration_cast<std::chrono::milliseconds>(ttl_) / 2;
        return std::clamp(half_ttl, std::chrono::milliseconds(250), std::chrono::milliseconds(2000));
    }

    void CacheManager::runMaintenanceCycle() {
        const auto now = CacheEntry::Clock::now();
        std::vector<std::shared_ptr<CacheEntry> > retired_entries;

        {
            std::lock_guard<std::mutex> lock(mutex_);

            // 1. Dynamic segment expansion up to max_size_ before evicting live entries
            size_t current_used = used_bytes_.load(std::memory_order_acquire);
            size_t current_cap = allocated_capacity_.load(std::memory_order_acquire);
            if (current_used > current_cap && current_cap < max_size_) {
                size_t next_cap = std::min(max_size_, std::max(current_used, current_cap * 2));
                allocated_capacity_.store(next_cap, std::memory_order_release);
                core::Logger::instance().notice(
                    "Cache segment expanded: " + std::to_string(current_cap) + " -> " +
                    std::to_string(next_cap) + " bytes (max=" + std::to_string(max_size_) + ")");
            }

            // 2. Sweep expired entries that have NO active readers
            for (auto it = cache_entries_.begin(); it != cache_entries_.end();) {
                auto& entry = it->second.cache_data;
                if (entry->isExpired(now) && entry->activeReaders() == 0) {
                    core::Logger::instance().debug("GC removing expired cache entry", -1, entry->url());
                    retired_entries.push_back(entry);
                    lru_list_.erase(it->second.lru_it);
                    it = cache_entries_.erase(it);
                } else {
                    ++it;
                }
            }

            // 3. Evict LRU entries with activeReaders() == 0 if memory exceeds allocated capacity
            current_cap = allocated_capacity_.load(std::memory_order_acquire);
            size_t tracked_bytes = 0;
            for (const auto& [u, node]: cache_entries_) {
                tracked_bytes += node.cache_data->accountedBytes();
            }

            auto lru_it = lru_list_.end();
            while (tracked_bytes > current_cap && lru_it != lru_list_.begin()) {
                --lru_it;
                auto map_it = cache_entries_.find(*lru_it);
                if (map_it == cache_entries_.end()) {
                    lru_it = lru_list_.erase(lru_it);
                    continue;
                }
                auto& entry = map_it->second.cache_data;
                if (entry->activeReaders() == 0) {
                    const size_t freed = entry->accountedBytes();
                    core::Logger::instance().debug(
                        "GC LRU evicting entry (" + std::to_string(freed) + " bytes)", -1, entry->url());
                    tracked_bytes = (tracked_bytes >= freed) ? (tracked_bytes - freed) : 0;
                    retired_entries.push_back(entry);
                    cache_entries_.erase(map_it);
                    lru_it = lru_list_.erase(lru_it);
                }
            }
        }

        // Destroy retired entries outside mutex_ so CacheEntry::~CacheEntry updates used_bytes_ lock-free
        retired_entries.clear();
    }
}
