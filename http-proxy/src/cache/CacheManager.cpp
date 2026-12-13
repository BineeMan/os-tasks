// src/cache/CacheManager.cpp
#include "cache/CacheManager.hpp"

#include "core/Logger.hpp"

#include <algorithm>

namespace proxy::cache {
    CacheManager::CacheManager(size_t initial_size, size_t max_size, std::chrono::seconds ttl)
        : initial_cache_size_(initial_size),
          cache_max_size_(max_size),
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
                return LookupResult { .cache_data = node.cache_data, .is_leader = false };
            }

            // Entry expired or failed -> remove from map so a fresh fetch starts.
            // Existing active readers keep their shared_ptr<CacheEntry> safely.
            lru_list_.erase(node.lru_it);
            cache_entries_.erase(it);
        }

        auto entry = std::make_shared<CacheEntry>(
            url,
            cache_max_size_,
            ttl_,
            [this](ssize_t delta) { onEntryBytesDelta(delta); },
            [this](const std::string& u, CacheEntry* raw) { invalidateEntry(u, raw); });

        entry->addReader();

        lru_list_.push_front(url);
        cache_entries_.emplace(url, MapNode {.cache_data = entry, .lru_it = lru_list_.begin()});

        core::Logger::instance().debug("Cache MISS -> starting upstream fetch", -1, url);
        return LookupResult { .cache_data = std::move(entry), .is_leader = true };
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

            // 1. Динамическое расширение сегмента памяти до max_size_ перед вытеснением живых записей
            const size_t currently_used = used_bytes_.load(std::memory_order_acquire);
            size_t current_capacity = allocated_capacity_.load(std::memory_order_acquire);
            if (currently_used > current_capacity && current_capacity < cache_max_size_) {
                size_t next_capacity = std::min(
                    cache_max_size_,
                    std::max(currently_used, current_capacity * 2)
                );
                allocated_capacity_.store(next_capacity, std::memory_order_release);
                core::Logger::instance().notice(
                    "Cache segment expanded: " + std::to_string(current_capacity) + " -> " +
                    std::to_string(next_capacity) + " bytes (max=" + std::to_string(cache_max_size_) + ")"
                );
            }

            // 2. Очистка просроченных записей, у которых НЕТ активных читателей
            for (auto it = cache_entries_.begin(); it != cache_entries_.end();) {
                auto& cache_entry = it->second.cache_data;
                if (cache_entry->isExpired(now) && cache_entry->activeReaders() == 0) {
                    core::Logger::instance().debug("GC removing expired cache entry", -1, cache_entry->url());
                    retired_entries.push_back(cache_entry);
                    lru_list_.erase(it->second.lru_it);
                    it = cache_entries_.erase(it);
                } else {
                    ++it;
                }
            }

            // 3. Вытеснение наиболее давно неиспользуемых записей (LRU) с activeReaders() == 0,
            // если память все еще превышает выделенную емкость
            current_capacity = allocated_capacity_.load(std::memory_order_acquire);
            size_t tracked_bytes = 0;
            for (const auto& [u, node]: cache_entries_) {
                tracked_bytes += node.cache_data->accountedBytes();
            }

            auto lru_it = lru_list_.end();
            while (tracked_bytes > current_capacity && lru_it != lru_list_.begin()) {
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

        // Уничтожить списанные записи вне mutex_, чтобы деструктор CacheEntry::~CacheEntry обновлял used_bytes_ без блокировок
        retired_entries.clear();
    }
}
