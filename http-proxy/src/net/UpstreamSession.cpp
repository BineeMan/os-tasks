#include "net/UpstreamSession.hpp"

#include "core/Logger.hpp"

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <system_error>

namespace proxy::net {
    UpstreamSession::UpstreamSession(EventLoop &loop,
                                     DnsResolver &resolver,
                                     http::HttpRequest request,
                                     std::string serialized_request_headers,
                                     Callbacks callbacks)
        : loop_(loop),
          resolver_(resolver),
          request_(std::move(request)),
          callbacks_(std::move(callbacks)),
          last_activity_(EventLoop::Clock::now()) {
        std::vector<uint8_t> hdr_bytes(serialized_request_headers.begin(), serialized_request_headers.end());
        write_queue_.push_back(std::move(hdr_bytes));
    }

    UpstreamSession::~UpstreamSession() {
        cleanupSocket();
    }

    void UpstreamSession::touchActivity() {
        last_activity_ = EventLoop::Clock::now();
    }

    void UpstreamSession::scheduleWatchdog() {
        if (watchdog_scheduled_ || state_ == State::Finished) {
            return;
        }
        watchdog_scheduled_ = true;

        std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
        loop_.runAfter(std::chrono::seconds(1), [weak_self]() {
            auto self = weak_self.lock();
            if (!self) {
                return;
            }
            self->watchdog_scheduled_ = false;
            if (self->state_ == State::Finished) {
                return;
            }
            if (self->read_paused_) {
                // Do not penalize upstream with 504 while waiting for slow client backpressure to clear
                self->touchActivity();
                self->scheduleWatchdog();
                return;
            }
            const auto elapsed = EventLoop::Clock::now() - self->last_activity_;
            if (elapsed >= kIoTimeout) {
                self->fail(504, "Upstream server timed out after 10 seconds");
                return;
            }
            self->scheduleWatchdog();
        });
    }

    void UpstreamSession::start() {
        if (state_ != State::Init) {
            return;
        }
        self_keepalive_ = shared_from_this();
        state_ = State::ResolvingDns;
        touchActivity();
        scheduleWatchdog();

        dns_cancel_token_ = std::make_shared<std::atomic<bool> >(false);
        std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
        EventLoop *loop_ptr = &loop_;

        resolver_.resolve(request_.host, request_.port, dns_cancel_token_,
                          [weak_self, loop_ptr](DnsResult result) {
                              loop_ptr->post([weak_self, res = std::move(result)]() mutable {
                                  auto self = weak_self.lock();
                                  if (!self || self->state_ != State::ResolvingDns) {
                                      return;
                                  }
                                  if (!res.success) {
                                      self->fail(502, res.error_message);
                                      return;
                                  }
                                  self->endpoints_ = std::move(res.endpoints);
                                  self->next_endpoint_idx_ = 0;
                                  self->state_ = State::Connecting;
                                  self->touchActivity();
                                  self->tryConnectNextEndpoint();
                              });
                          });
    }

    void UpstreamSession::appendRequestBody(std::vector<uint8_t> &&chunk) {
        if (state_ == State::Finished || chunk.empty()) {
            return;
        }
        write_queue_.push_back(std::move(chunk));
        if (state_ == State::ActiveIo && sock_.valid()) {
            updatePollEvents();
        }
    }

    void UpstreamSession::setReadPaused(bool paused) {
        if (read_paused_ == paused || state_ == State::Finished) {
            return;
        }
        read_paused_ = paused;
        if (!read_paused_) {
            touchActivity();
        }
        if (state_ == State::ActiveIo && sock_.valid()) {
            updatePollEvents();
        }
    }

    void UpstreamSession::cancel() {
        if (state_ == State::Finished) {
            return;
        }
        state_ = State::Finished;
        if (dns_cancel_token_) {
            dns_cancel_token_->store(true, std::memory_order_release);
        }
        cleanupSocket();
        callbacks_ = Callbacks{};
        self_keepalive_.reset();
    }

    void UpstreamSession::cleanupSocket() {
        if (sock_.valid()) {
            loop_.removeFd(sock_.fd());
            sock_.close();
        }
    }

    void UpstreamSession::fail(int status_code, const std::string &reason) {
        if (state_ == State::Finished) {
            return;
        }
        const int fd = sock_.valid() ? sock_.fd() : -1;
        core::Logger::instance().error(reason, fd, request_.canonical_url);

        state_ = State::Finished;
        if (dns_cancel_token_) {
            dns_cancel_token_->store(true, std::memory_order_release);
        }
        cleanupSocket();

        auto cb = std::move(callbacks_.on_error);
        callbacks_ = Callbacks{};
        if (cb) {
            cb(status_code, reason);
        }
        self_keepalive_.reset();
    }

    void UpstreamSession::succeed() {
        if (state_ == State::Finished) {
            return;
        }
        state_ = State::Finished;
        cleanupSocket();

        auto cb = std::move(callbacks_.on_complete);
        callbacks_ = Callbacks{};
        if (cb) {
            cb();
        }
        self_keepalive_.reset();
    }

    void UpstreamSession::tryConnectNextEndpoint() {
        while (next_endpoint_idx_ < endpoints_.size()) {
            const auto &ep = endpoints_[next_endpoint_idx_++];
            cleanupSocket();

            try {
                sock_ = Socket::createNonBlockingTcp(ep.family);
            } catch (const std::exception &ex) {
                core::Logger::instance().warn(std::string("Socket creation failed for endpoint: ") + ex.what(),
                                              -1, request_.canonical_url);
                continue;
            }

            int rc = ::connect(sock_.fd(), reinterpret_cast<const sockaddr *>(&ep.addr), ep.addrlen);
            if (rc == 0) {
                connect_in_progress_ = false;
                state_ = State::ActiveIo;
                touchActivity();

                std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
                loop_.addFd(sock_.fd(), POLLIN | POLLOUT, [weak_self](short revents) {
                    if (auto self = weak_self.lock()) {
                        self->handleSocketEvent(revents);
                    }
                });
                updatePollEvents();
                return;
            }

            if (errno == EINPROGRESS) {
                connect_in_progress_ = true;
                touchActivity();

                std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
                loop_.addFd(sock_.fd(), POLLOUT, [weak_self](short revents) {
                    if (auto self = weak_self.lock()) {
                        self->handleSocketEvent(revents);
                    }
                });
                return;
            }

            core::Logger::instance().warn(std::string("Immediate connect error: ") + std::strerror(errno),
                                          sock_.fd(), request_.canonical_url);
        }

        fail(502, "Failed to establish TCP connection to upstream server");
    }

    void UpstreamSession::handleSocketEvent(short revents) {
        if (state_ == State::Finished) {
            return;
        }

        if (connect_in_progress_) {
            handleConnectCompletion();
            return;
        }

        if (revents & POLLOUT) {
            handleWrite();
            if (state_ == State::Finished) {
                return;
            }
        }

        if (revents & (POLLIN | POLLHUP | POLLERR)) {
            handleRead();
        }
    }

    void UpstreamSession::handleConnectCompletion() {
        int err = sock_.getPendingError();
        if (err != 0) {
            core::Logger::instance().warn(std::string("TCP connect failed: ") + std::strerror(err),
                                          sock_.fd(), request_.canonical_url);
            tryConnectNextEndpoint();
            return;
        }

        connect_in_progress_ = false;
        state_ = State::ActiveIo;
        touchActivity();
        updatePollEvents();
    }

    void UpstreamSession::updatePollEvents() {
        if (!sock_.valid() || state_ != State::ActiveIo) {
            return;
        }
        short events = 0;
        if (!read_paused_) {
            events |= POLLIN;
        }
        if (!write_queue_.empty()) {
            events |= POLLOUT;
        }
        loop_.updateFd(sock_.fd(), events);
    }

    void UpstreamSession::handleWrite() {
        while (!write_queue_.empty()) {
            const auto &front = write_queue_.front();
            const uint8_t *ptr = front.data() + front_write_offset_;
            const size_t rem = front.size() - front_write_offset_;

            ssize_t n = ::send(sock_.fd(), ptr, rem, MSG_NOSIGNAL);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                if (errno == EINTR) {
                    continue;
                }
                fail(502, std::string("Failed sending request to upstream: ") + std::strerror(errno));
                return;
            }
            if (n > 0) {
                touchActivity();
                front_write_offset_ += static_cast<size_t>(n);
                if (front_write_offset_ >= front.size()) {
                    write_queue_.pop_front();
                    front_write_offset_ = 0;
                }
            }
        }

        updatePollEvents();
    }

    void UpstreamSession::handleRead() {
        uint8_t buf[16384];

        while (!read_paused_ && state_ == State::ActiveIo) {
            ssize_t n = ::recv(sock_.fd(), buf, sizeof(buf), 0);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                if (errno == EINTR) {
                    continue;
                }
                fail(502, std::string("Error reading from upstream server: ") + std::strerror(errno));
                return;
            }

            if (n == 0) {
                // Upstream closed connection (EOF)
                if (!response_parser_.headersComplete()) {
                    fail(502, "Upstream server closed connection before sending complete HTTP headers");
                    return;
                }
                const auto &head = response_parser_.responseHead();
                const bool no_body = (request_.method == http::HttpMethod::HEAD) ||
                                     (head.status_code >= 100 && head.status_code < 200) ||
                                     head.status_code == 204 || head.status_code == 304;
                if (!no_body) {
                    if (head.is_chunked) {
                        fail(502, "Upstream server closed connection before final chunk");
                        return;
                    }
                    if (head.content_length.has_value() && body_bytes_received_ < *head.content_length) {
                        fail(502, "Upstream server closed connection prematurely before Content-Length");
                        return;
                    }
                }
                succeed();
                return;
            }

            touchActivity();
            processIncomingBytes(buf, static_cast<size_t>(n));
        }
    }

    void UpstreamSession::processIncomingBytes(const uint8_t *data, size_t len) {
        if (!response_parser_.headersComplete()) {
            http::ParseResult res = response_parser_.feed(data, len);
            if (res == http::ParseResult::NeedMoreData) {
                return;
            }
            if (res != http::ParseResult::Complete) {
                fail(502, "Upstream server returned invalid HTTP response headers");
                return;
            }

            const auto &head = response_parser_.responseHead();
            const bool is_head = (request_.method == http::HttpMethod::HEAD);
            std::string serialized = response_parser_.serializeHeadersForClient(is_head);

            if (callbacks_.on_headers) {
                callbacks_.on_headers(head, serialized);
            }
            if (state_ == State::Finished) {
                return;
            }

            const bool no_body = is_head ||
                                 (head.status_code >= 100 && head.status_code < 200) ||
                                 head.status_code == 204 || head.status_code == 304 ||
                                 (!head.is_chunked && head.content_length.has_value() && *head.content_length == 0);
            if (no_body) {
                succeed();
                return;
            }

            std::vector<uint8_t> rem = response_parser_.takeBodyRemainder();
            if (!rem.empty()) {
                processIncomingBytes(rem.data(), rem.size());
            }
            return;
        }

        // Headers already parsed -> process body bytes
        const auto &head = response_parser_.responseHead();
        if (head.is_chunked) {
            std::vector<uint8_t> decoded;
            decoded.reserve(len);
            auto status = chunked_decoder_.decode(data, len, decoded);
            if (status == http::ChunkedDecoder::Status::Error) {
                fail(502, "Upstream server sent malformed chunked body");
                return;
            }
            if (!decoded.empty()) {
                body_bytes_received_ += decoded.size();
                if (callbacks_.on_body_chunk) {
                    callbacks_.on_body_chunk(std::move(decoded));
                }
                if (state_ == State::Finished) {
                    return;
                }
            }
            if (status == http::ChunkedDecoder::Status::Complete) {
                succeed();
            }
            return;
        }

        size_t usable = len;
        if (head.content_length.has_value()) {
            const size_t expected = *head.content_length;
            if (body_bytes_received_ >= expected) {
                succeed();
                return;
            }
            const size_t remaining = expected - body_bytes_received_;
            if (usable > remaining) {
                usable = remaining;
            }
        }

        if (usable > 0) {
            std::vector<uint8_t> chunk(data, data + usable);
            body_bytes_received_ += usable;
            if (callbacks_.on_body_chunk) {
                callbacks_.on_body_chunk(std::move(chunk));
            }
            if (state_ == State::Finished) {
                return;
            }
        }

        if (head.content_length.has_value() && body_bytes_received_ >= *head.content_length) {
            succeed();
        }
    }
}
