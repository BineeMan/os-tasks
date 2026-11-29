// src/cache/CacheGCWorker.hpp
#pragma once

#include "cache/CacheManager.hpp"

#include <atomic>
#include <thread>

namespace proxy::cache {

    class CacheGCWorker {
    public:
        explicit CacheGCWorker(CacheManager& manager);
        ~CacheGCWorker();

        CacheGCWorker(const CacheGCWorker&) = delete;
        CacheGCWorker& operator=(const CacheGCWorker&) = delete;

        void start();
        void stop();

    private:
        void threadLoop();

        CacheManager& manager_;
        std::atomic<bool> running_{false};
        std::thread thread_;
    };

} // namespace proxy::cache