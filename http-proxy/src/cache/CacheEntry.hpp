#pragma once

#include "http/HttpTypes.hpp"
#include "net/EventLoop.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace proxy::cache {
    class CacheEntry {
    public:
        using Clock = std::chrono::steady_clock;
        using BytesDeltaCallback = std::function<void(ssize_t delta)>;
        using InvalidateCallback = std::function<void(const std::string& url, CacheEntry* self)>;
        using PauseUpstreamCallback = std::function<void(bool paused)>;
        using CancelUpstreamCallback = std::function<void()>;

        enum class State {
            Loading,
            Complete,
            Failed,
            Bypassed // Exceeds --cache-max-size or non-200 status: stream pass-through without storing in cache
        };

        struct ReadResult {
            std::vector<uint8_t> bytes;
            bool eof = false;
            bool has_error = false;
            int error_code = 502;
            std::string error_reason;
        };

        CacheEntry(std::string url,
                   size_t max_cache_size,
                   std::chrono::seconds ttl,
                   BytesDeltaCallback on_bytes_delta,
                   InvalidateCallback on_invalidate);

        ~CacheEntry();

        CacheEntry(const CacheEntry&) = delete;

        CacheEntry& operator=(const CacheEntry&) = delete;

        // Reader lifecycle
        void addReader() noexcept;

        void releaseReader() noexcept;

        size_t activeReaders() const noexcept { return active_readers_.load(std::memory_order_acquire); }

        uint64_t subscribe(net::EventLoop* loop, std::function<void()> on_update);

        void unsubscribe(uint64_t sub_id);

        void updateSubscriberOffset(uint64_t sub_id, size_t offset, bool backpressure_paused);

        // Producer (UpstreamSession) interface
        void setUpstreamPauseCallback(PauseUpstreamCallback cb);

        void onUpstreamHeaders(const http::HttpResponseHead& http_head, std::string serialized_headers);

        void appendBodyChunk(std::vector<uint8_t>&& chunk);

        void markComplete();

        void markError(int status_code, std::string reason);

        void setUpstreamCancelCallback(CancelUpstreamCallback cb);

        // Consumer (ClientSession) interface
        std::optional<std::string> getHeadersIfReady() const;

        ReadResult readFrom(size_t offset, size_t max_bytes) const;

        // Cache metadata & GC inspection
        const std::string& url() const noexcept { return url_; }
        size_t accountedBytes() const noexcept { return accounted_bytes_.load(std::memory_order_acquire); }

        bool isExpired(Clock::time_point now) const;

        bool isReusableForNewReader(Clock::time_point now) const;

        bool isBypassed() const;

    private:
        struct Subscriber {
            uint64_t id = 0;
            net::EventLoop* event_loop = nullptr;
            std::function<void()> on_update;
            size_t read_offset = 0;
            bool paused = false;
        };

        void notifySubscribersLocked(std::vector<std::pair<net::EventLoop *, std::function<void()> > >& out);

        void dispatchNotifications(std::vector<std::pair<net::EventLoop *, std::function<void()> > >& targets);

        void updateAccountedBytesLocked(size_t new_accounted);

        void switchToBypassedLocked(CancelUpstreamCallback& cancel_out);

        void trimBypassedBufferLocked();

        void evaluateUpstreamBackpressureLocked();

        const std::string url_;
        const size_t max_cache_size_;
        const std::chrono::seconds ttl_;
        BytesDeltaCallback on_bytes_delta_;
        InvalidateCallback on_invalidate_;

        mutable std::mutex mutex_;
        State state_ = State::Loading;

        bool headers_ready_ = false;
        std::string serialized_headers_;
        std::string content_type_;

        std::vector<uint8_t> data_;
        size_t base_offset_ = 0; // Non-zero only when Bypassed trims consumed prefix

        int error_code_ = 502;
        std::string error_reason_;

        Clock::time_point expires_at_{};
        std::atomic<size_t> active_readers_{0};
        std::atomic<size_t> accounted_bytes_{0};

        uint64_t next_sub_id_ = 1;
        std::vector<Subscriber> subscribers_;

        PauseUpstreamCallback pause_upstream_cb_;
        CancelUpstreamCallback cancel_upstream_cb_;
        bool upstream_paused_ = false;
    };
}
