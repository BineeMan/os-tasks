// src/cache/CacheGCWorker.cpp
#include "cache/CacheGCWorker.hpp"

#include "core/Logger.hpp"

namespace proxy::cache {

    CacheGCWorker::CacheGCWorker(CacheManager& manager) : manager_(manager) {}

    CacheGCWorker::~CacheGCWorker() {
        stop();
    }

    void CacheGCWorker::start() {
        bool expected = false;
        if (!running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }
        thread_ = std::thread(
            [this]() {
                threadLoop();
            }
        );
    }

    void CacheGCWorker::stop() {
        bool expected = true;
        if (!running_.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
            return;
        }
        manager_.notifyGcWorker();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    void CacheGCWorker::threadLoop() {
        core::Logger::instance().debug("CacheGCWorker thread started");
        while (running_.load(std::memory_order_acquire)) {
            {
                std::unique_lock<std::mutex> lock(manager_.gcMutex());
                if (!running_.load(std::memory_order_acquire)) {
                    break;
                }
                manager_.waitForGcTrigger(lock, manager_.timeUntilNextMaintenance());
            }
            if (!running_.load(std::memory_order_acquire)) {
                break;
            }
            manager_.runMaintenanceCycle();
        }
        core::Logger::instance().debug("CacheGCWorker thread stopped");
    }

}