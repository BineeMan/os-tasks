// src/cache/CacheManager.hpp
#pragma once

#include "cache/CacheEntry.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace proxy::cache {

class CacheManager {
public:
    struct LookupResult {
        std::shared_ptr<CacheEntry> cache_data;
        bool is_leader = false; // True if caller must start upstream fetch
    };

    CacheManager(size_t initial_size, size_t max_size, std::chrono::seconds ttl);
    ~CacheManager() = default;

    CacheManager(const CacheManager&) = delete;
    CacheManager& operator=(const CacheManager&) = delete;

    // lookup/creation for GET requests.
    LookupResult acquireOrCreate(const std::string& url);

    // Removes an entry from active lookup map (e.g., on upstream error or > max_size).
    void invalidateEntry(const std::string& url, CacheEntry* target);

    // Invoked by CacheGCWorker background thread.
    void runMaintenanceCycle();
    std::chrono::milliseconds timeUntilNextMaintenance() const;

    void notifyGcWorker();
    void waitForGcTrigger(std::unique_lock<std::mutex>& lock, std::chrono::milliseconds timeout);
    std::mutex& gcMutex() noexcept { return gc_mutex_; }

    size_t usedBytes() const noexcept { return used_bytes_.load(std::memory_order_acquire); }
    size_t allocatedCapacity() const noexcept { return allocated_capacity_.load(std::memory_order_acquire); }
    size_t maxSize() const noexcept { return cache_max_size_; }

private:
    struct MapNode {
        std::shared_ptr<CacheEntry> cache_data;
        std::list<std::string>::iterator lru_it;
    };
    mutable std::mutex mutex_;
    std::unordered_map<std::string, MapNode> cache_entries_; // Ключ кэша - нормализованный URL (http://<host>[:<port>]<path>[?<query>])
    std::list<std::string> lru_list_; // Front = most recently used, Back = least recently used

    void onEntryBytesDelta(ssize_t delta);

    const size_t initial_cache_size_;
    const size_t cache_max_size_;
    const std::chrono::seconds ttl_;

    std::atomic<size_t> allocated_capacity_;
    std::atomic<size_t> used_bytes_{0};


    mutable std::mutex gc_mutex_;
    std::condition_variable gc_condition_variable_;
    bool gc_wakeup_flag_ = false;
};

} // namespace proxy::cache