#include "cache/CacheEntry.hpp"

#include "core/Logger.hpp"

#include <algorithm>

namespace proxy::cache {
    CacheEntry::CacheEntry(std::string url,
                           size_t max_cache_size,
                           std::chrono::seconds ttl,
                           BytesDeltaCallback on_bytes_delta,
                           InvalidateCallback on_invalidate)
        : url_(std::move(url)),
          max_cache_size_(max_cache_size),
          ttl_(ttl),
          on_bytes_delta_(std::move(on_bytes_delta)),
          on_invalidate_(std::move(on_invalidate)) {
    }

    CacheEntry::~CacheEntry() {
        const size_t prev = accounted_bytes_.exchange(0, std::memory_order_acq_rel);
        if (prev > 0 && on_bytes_delta_) {
            on_bytes_delta_(-static_cast<ssize_t>(prev));
        }
    }

    void CacheEntry::addReader() noexcept {
        active_readers_.fetch_add(1, std::memory_order_acq_rel);
    }

    void CacheEntry::releaseReader() noexcept {
        const size_t prev = active_readers_.fetch_sub(1, std::memory_order_acq_rel);
        if (prev == 1) {
            CancelUpstreamCallback cancel_cb;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (state_ == State::Bypassed) {
                    data_.clear();
                    data_.shrink_to_fit();
                    base_offset_ = 0;
                    updateAccountedBytesLocked(0);
                    cancel_cb = std::move(cancel_upstream_cb_);
                }
            }
            if (cancel_cb) {
                cancel_cb();
            }
        }
    }

    void CacheEntry::updateAccountedBytesLocked(size_t new_accounted) {
        const size_t old = accounted_bytes_.exchange(new_accounted, std::memory_order_acq_rel);
        if (old != new_accounted && on_bytes_delta_) {
            on_bytes_delta_(static_cast<ssize_t>(new_accounted) - static_cast<ssize_t>(old));
        }
    }

    void CacheEntry::notifySubscribersLocked(
        std::vector<std::pair<net::EventLoop*, std::function<void()>>>& out
    ) {
        out.reserve(subscribers_.size());
        for (const auto& sub: subscribers_) {
            if (sub.event_loop && sub.on_update) {
                out.emplace_back(sub.event_loop, sub.on_update);
            }
        }
    }

    void CacheEntry::dispatchNotifications(
        std::vector<std::pair<net::EventLoop *, std::function<void()> > >& targets) {
        for (auto& [loop, cb]: targets) {
            if (loop && cb) {
                loop->post(std::move(cb));
            }
        }
    }

    uint64_t CacheEntry::subscribe(net::EventLoop* loop, std::function<void()> on_update) {
        uint64_t id = 0;
        bool notify_immediately = false;
        std::function<void()> immediate_cb;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            id = next_sub_id_++;
            subscribers_.push_back(Subscriber{
                .id = id, .event_loop = loop, .on_update = on_update, .read_offset = 0, .paused = false
            });

            if (headers_ready_ || state_ == State::Complete || state_ == State::Failed) {
                notify_immediately = true;
                immediate_cb = std::move(on_update);
            }
        }

        if (notify_immediately && loop && immediate_cb) {
            loop->post(std::move(immediate_cb));
        }
        return id;
    }

    void CacheEntry::unsubscribe(uint64_t sub_id) {
        PauseUpstreamCallback pause_cb;
        bool new_paused_state = false;
        bool pause_changed = false;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            std::erase_if(
                subscribers_,
                [sub_id](const Subscriber& s) { return s.id == sub_id; }
            );

            if (state_ == State::Bypassed) {
                trimBypassedBufferLocked();
                const bool prev_paused = upstream_paused_;
                evaluateUpstreamBackpressureLocked();
                if (prev_paused != upstream_paused_ && pause_upstream_cb_) {
                    pause_changed = true;
                    new_paused_state = upstream_paused_;
                    pause_cb = pause_upstream_cb_;
                }
            }
        }

        if (pause_changed && pause_cb) {
            pause_cb(new_paused_state);
        }
    }

    void CacheEntry::updateSubscriberOffset(uint64_t sub_id, size_t offset, bool backpressure_paused) {
        PauseUpstreamCallback pause_cb;
        bool new_paused_state = false;
        bool pause_changed = false;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& sub: subscribers_) {
                if (sub.id == sub_id) {
                    sub.read_offset = offset;
                    sub.paused = backpressure_paused;
                    break;
                }
            }

            if (state_ == State::Bypassed) {
                trimBypassedBufferLocked();
                bool prev_paused = upstream_paused_;
                evaluateUpstreamBackpressureLocked();
                if (prev_paused != upstream_paused_ && pause_upstream_cb_) {
                    pause_changed = true;
                    new_paused_state = upstream_paused_;
                    pause_cb = pause_upstream_cb_;
                }
            }
        }

        if (pause_changed && pause_cb) {
            pause_cb(new_paused_state);
        }
    }

    void CacheEntry::setUpstreamPauseCallback(PauseUpstreamCallback cb) {
        std::lock_guard<std::mutex> lock(mutex_);
        pause_upstream_cb_ = std::move(cb);
    }

    void CacheEntry::setUpstreamCancelCallback(CancelUpstreamCallback cb) {
        bool cancel_immediately = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_ == State::Bypassed && active_readers_.load(std::memory_order_acquire) == 0) {
                cancel_immediately = true;
            } else {
                cancel_upstream_cb_ = std::move(cb);
            }
        }
        if (cancel_immediately && cb) {
            cb();
        }
    }

    void CacheEntry::switchToBypassedLocked(CancelUpstreamCallback& cancel_out) {
        if (state_ == State::Bypassed) {
            return;
        }
        state_ = State::Bypassed;
        updateAccountedBytesLocked(0);
        trimBypassedBufferLocked();
        if (active_readers_.load(std::memory_order_acquire) == 0) {
            data_.clear();
            data_.shrink_to_fit();
            base_offset_ = 0;
            cancel_out = std::move(cancel_upstream_cb_);
        }
    }

    void CacheEntry::trimBypassedBufferLocked() {
        if (subscribers_.empty()) {
            base_offset_ += data_.size();
            data_.clear();
            return;
        }
        size_t min_offset = subscribers_.front().read_offset;
        for (const auto& sub: subscribers_) {
            min_offset = std::min(min_offset, sub.read_offset);
        }
        if (min_offset > base_offset_) {
            size_t trim = std::min(min_offset - base_offset_, data_.size());
            data_.erase(data_.begin(), data_.begin() + static_cast<std::ptrdiff_t>(trim));
            base_offset_ += trim;
        }
    }

    void CacheEntry::evaluateUpstreamBackpressureLocked() {
        if (state_ != State::Bypassed) {
            upstream_paused_ = false;
            return;
        }
        bool any_paused = false;
        for (const auto& sub: subscribers_) {
            if (sub.paused) {
                any_paused = true;
                break;
            }
        }
        upstream_paused_ = any_paused || (data_.size() > 512 * 1024);
    }

    // принимает от UpstreamSession распарсенные и готовые к отправке заголовки ответа сервера,
    // решает, можно ли кэшировать этот ресурс, и будит всех ожидающих клиентов.
    void CacheEntry::onUpstreamHeaders(const http::HttpResponseHead& http_head, std::string serialized_headers) {
        std::vector<std::pair<net::EventLoop*, std::function<void()>>> targets;
        bool should_invalidate = false;
        CancelUpstreamCallback cancel_cb;

        {
            std::lock_guard lock(mutex_);
            if (state_ == State::Failed) {
                return;
            }

            serialized_headers_ = std::move(serialized_headers);
            content_type_ = http_head.content_type;
            headers_ready_ = true;

            // Only HTTP 200 responses within max_cache_size are cached.
            const bool non_cacheable_status = (http_head.status_code != 200);
            const bool exceeds_max_size =
                    http_head.content_length.has_value() && (*http_head.content_length > max_cache_size_);

            // Не кешируем, если первышаем размер
            if (non_cacheable_status || exceeds_max_size) {
                if (exceeds_max_size) {
                    core::Logger::instance().info(
                        "Resource exceeds --cache-max-size (" + std::to_string(*http_head.content_length) +
                        " > " + std::to_string(max_cache_size_) + "), streaming without caching",
                        -1, url_);
                }
                switchToBypassedLocked(cancel_cb);
                should_invalidate = true;
            } else {
                if (http_head.content_length.has_value() && *http_head.content_length > 0) {
                    data_.reserve(*http_head.content_length);
                }
                updateAccountedBytesLocked(serialized_headers_.size());
            }

            notifySubscribersLocked(targets);
        }

        if (should_invalidate && on_invalidate_) {
            on_invalidate_(url_, this);
        }
        if (cancel_cb) {
            cancel_cb();
        }
        dispatchNotifications(targets);
    }

    void CacheEntry::appendBodyChunk(std::vector<uint8_t>&& chunk) {
        if (chunk.empty()) {
            return;
        }

        std::vector<std::pair<net::EventLoop *, std::function<void()> > > targets;
        bool should_invalidate = false;
        PauseUpstreamCallback pause_cb;
        CancelUpstreamCallback cancel_cb;
        bool new_paused_state = false;
        bool pause_changed = false;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_ == State::Failed) {
                return;
            }

            data_.insert(data_.end(), chunk.begin(), chunk.end());

            if (state_ == State::Loading) {
                const size_t total_entry_bytes = serialized_headers_.size() + data_.size();

                // Если запись превышает max_cache_size_, то переводим в bypassed режим на лету
                if (total_entry_bytes > max_cache_size_) {
                    core::Logger::instance().info(
                        "Streamed resource exceeded --cache-max-size (" +
                        std::to_string(total_entry_bytes) + " > " + std::to_string(max_cache_size_) +
                        "), switching to pass-through",
                        -1, url_);
                    switchToBypassedLocked(cancel_cb);
                    should_invalidate = true;
                } else {
                    updateAccountedBytesLocked(total_entry_bytes);
                }
            }

            if (state_ == State::Bypassed) {
                bool prev_paused = upstream_paused_;
                evaluateUpstreamBackpressureLocked();
                if (prev_paused != upstream_paused_ && pause_upstream_cb_) {
                    pause_changed = true;
                    new_paused_state = upstream_paused_;
                    pause_cb = pause_upstream_cb_;
                }
            }

            notifySubscribersLocked(targets);
        }

        if (should_invalidate && on_invalidate_) {
            on_invalidate_(url_, this);
        }
        if (cancel_cb) {
            cancel_cb();
        }
        if (pause_changed && pause_cb) {
            pause_cb(new_paused_state);
        }
        dispatchNotifications(targets);
    }

    void CacheEntry::markComplete() {
        std::vector<std::pair<net::EventLoop*, std::function<void()>>> targets;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_ == State::Failed) {
                return;
            }

            if (state_ == State::Loading) {
                state_ = State::Complete;
                expires_at_ = Clock::now() + ttl_;
                core::Logger::instance().debug(
                    "Cached entry complete (" + std::to_string(data_.size()) + " bytes, MIME='" +
                    content_type_ + "', TTL=" + std::to_string(ttl_.count()) + "s)",
                    -1, url_);
            } else if (state_ == State::Bypassed) {
                // Keep Bypassed state; once readers finish, data_ is cleared
                expires_at_ = Clock::now();
            }

            pause_upstream_cb_ = nullptr;
            cancel_upstream_cb_ = nullptr;
            notifySubscribersLocked(targets);
        }

        dispatchNotifications(targets);
    }

    void CacheEntry::markError(int status_code, std::string reason) {
        std::vector<std::pair<net::EventLoop *, std::function<void()> > > targets;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_ == State::Failed || state_ == State::Complete) {
                return;
            }
            state_ = State::Failed;
            error_code_ = status_code;
            error_reason_ = std::move(reason);
            pause_upstream_cb_ = nullptr;
            cancel_upstream_cb_ = nullptr;
            updateAccountedBytesLocked(0);

            notifySubscribersLocked(targets);
        }

        if (on_invalidate_) {
            on_invalidate_(url_, this);
        }
        dispatchNotifications(targets);
    }

    std::optional<std::string> CacheEntry::getHeadersIfReady() const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!headers_ready_) {
            return std::nullopt;
        }
        return serialized_headers_;
    }

    CacheEntry::ReadResult CacheEntry::readFrom(size_t offset, size_t max_bytes) const {
        ReadResult res;
        std::lock_guard<std::mutex> lock(mutex_);

        if (state_ == State::Failed) {
            res.has_error = true;
            res.error_code = error_code_;
            res.error_reason = error_reason_;
            return res;
        }

        const size_t total_available_offset = base_offset_ + data_.size();
        if (offset < total_available_offset) {
            const size_t rel_start = (offset >= base_offset_) ? (offset - base_offset_) : 0;
            const size_t avail = data_.size() - rel_start;
            const size_t to_copy = std::min(avail, max_bytes);
            res.bytes.assign(
                data_.begin() + static_cast<std::ptrdiff_t>(rel_start),
                data_.begin() + static_cast<std::ptrdiff_t>(rel_start + to_copy));
        }

        const size_t next_offset = offset + res.bytes.size();
        const bool producer_done =
                (state_ == State::Complete) || (state_ == State::Bypassed && expires_at_ != Clock::time_point{});
        if (producer_done && next_offset >= total_available_offset) {
            res.eof = true;
        }

        return res;
    }

    bool CacheEntry::isExpired(Clock::time_point now) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == State::Failed || state_ == State::Bypassed) {
            return true;
        }
        if (state_ == State::Complete && now >= expires_at_) {
            return true;
        }
        return false;
    }

    bool CacheEntry::isReusableForNewReader(Clock::time_point now) const {
        std::lock_guard lock(mutex_);
        if (state_ == State::Loading) {
            return true;
        }
        if (state_ == State::Complete && now < expires_at_) {
            return true;
        }
        return false;
    }

    bool CacheEntry::isBypassed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return state_ == State::Bypassed;
    }
}
