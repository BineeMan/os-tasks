#include "net/UpstreamSession.hpp"

#include "core/Logger.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <utility>

namespace proxy::net {
    UpstreamSession::UpstreamSession(EventLoop& loop,
                                     DnsResolver& dns_resolver,
                                     http::HttpRequest request,
                                     std::string serialized_request,
                                     Callbacks callbacks)
        : event_loop_(loop),
          dns_resolver_(dns_resolver),
          request_(std::move(request)),
          callbacks_(std::move(callbacks)),
          write_buffer_(std::move(serialized_request)),
          last_activity_(EventLoop::Clock::now()) {
    }

    UpstreamSession::~UpstreamSession() {
        cleanupSocket();
    }

    void UpstreamSession::start() {
        if (state_ != State::Init) {
            return;
        }

        self_keepalive_ = shared_from_this();
        state_ = State::ResolvingDns;
        resetLastActivity();
        addScheduleWatchdogTimer();

        std::weak_ptr weak_self = shared_from_this();
        dns_resolver_.resolveAsync(request_.host, request_.port, event_loop_, [weak_self](DnsResult dns) {
            if (auto self = weak_self.lock()) {
                self->onDnsResolved(std::move(dns));
            }
        });
    }

    void UpstreamSession::onDnsResolved(DnsResult dns) {
        if (state_ != State::ResolvingDns) {
            return;
        }

        if (!dns.success) {
            fail(502, dns.error_message);
            return;
        }

        endpoints_ = std::move(dns.endpoints);
        next_endpoint_idx_ = 0;
        state_ = State::Connecting;
        resetLastActivity();
        tryConnectNextEndpoint();
    }

    void UpstreamSession::cancel() {
        if (state_ == State::Finished) {
            return;
        }
        state_ = State::Finished;
        cleanupSocket();
        callbacks_ = Callbacks{};
        self_keepalive_.reset();
    }

    void UpstreamSession::setReadPaused(bool paused) {
        if (read_paused_ == paused) {
            return;
        }
        read_paused_ = paused;
        if (state_ == State::ActiveIo && socket_.valid()) {
            updateSocketEvents();
        }
    }

    void UpstreamSession::tryConnectNextEndpoint() {
        while (next_endpoint_idx_ < endpoints_.size()) {
            const ResolvedEndpoint& endpoint = endpoints_[next_endpoint_idx_++];
            try {
                Socket sock = Socket::createNonBlockingTcp(endpoint.family);
                const int code = ::connect(
                    sock.fd(),
                    reinterpret_cast<const sockaddr *>(&endpoint.addr),
                    endpoint.addrlen
                );

                if (code < 0 && errno != EINPROGRESS && errno != EINTR) {
                    continue;
                }

                socket_ = std::move(sock);
                std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
                event_loop_.addFd(socket_.fd(), POLLOUT, [weak_self](short revents) {
                    if (auto self = weak_self.lock()) {
                        self->handleSocketEvent(revents);
                    }
                });

                if (code == 0) {
                    onConnected();
                }
                return;
            } catch (const std::exception&) {
                // Try next resolved address
            }
        }

        fail(502, "Failed to connect to upstream " + request_.host_header);
    }

    void UpstreamSession::onConnected() {
        state_ = State::ActiveIo;
        resetLastActivity();
        updateSocketEvents();
    }

    void UpstreamSession::handleSocketEvent(short revents) {
        if (state_ == State::Finished) {
            return;
        }

        if (state_ == State::Connecting) {
            if (revents & (POLLOUT | POLLERR | POLLHUP)) {
                if (socket_.getPendingError() == 0) {
                    onConnected();
                } else {
                    cleanupSocket();
                    tryConnectNextEndpoint();
                }
            }
            return;
        }

        if (state_ == State::ActiveIo) {
            if ((revents & POLLOUT) && write_offset_ < write_buffer_.size()) {
                handleWrite();
            }
            if (state_ == State::Finished) {
                return;
            }
            if (revents & (POLLIN | POLLHUP | POLLERR)) {
                handleRead();
            }
        }
    }

    void UpstreamSession::handleWrite() {
        while (write_offset_ < write_buffer_.size()) {
            const ssize_t sent = ::send(
                socket_.fd(),
                write_buffer_.data() + write_offset_,
                write_buffer_.size() - write_offset_,
                MSG_NOSIGNAL
            );

            if (sent > 0) {
                write_offset_ += static_cast<size_t>(sent);
                resetLastActivity();
            } else if (sent < 0) {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                fail(502, "Upstream send error: " + std::string(std::strerror(errno)));
                return;
            }
        }

        if (write_offset_ >= write_buffer_.size()) {
            write_buffer_.clear();
            write_buffer_.shrink_to_fit();
            updateSocketEvents();
        }
    }

    void UpstreamSession::handleRead() {
        char buf[65536];

        while (!read_paused_ && state_ == State::ActiveIo) {
            const ssize_t n = ::recv(socket_.fd(), buf, sizeof(buf), 0);
            if (n > 0) {
                resetLastActivity();

                if (!response_parser_.isComplete()) {
                    const http::ParseResult res = response_parser_.feed(buf, static_cast<size_t>(n));
                    if (res == http::ParseResult::Incomplete) {
                        continue;
                    }
                    if (res != http::ParseResult::Complete) {
                        fail(502, "Invalid HTTP response from upstream");
                        return;
                    }

                    const auto& head = response_parser_.head();
                    std::string serialized_headers = response_parser_.serializeHeadersForClient();
                    if (callbacks_.on_headers) {
                        callbacks_.on_headers(head, serialized_headers);
                    }
                    if (state_ == State::Finished) {
                        return;
                    }

                    // Responses without body (1xx, 204, 304)
                    if ((head.status_code >= 100 && head.status_code < 200) ||
                        head.status_code == 204 || head.status_code == 304) {
                        complete();
                        return;
                    }

                    std::vector<uint8_t> body = response_parser_.bodyRemainder();
                    response_parser_.clearBodyRemainder();
                    if (!body.empty()) {
                        processBodyBytes(body.data(), body.size());
                    } else if (head.content_length.has_value() && *head.content_length == 0) {
                        complete();
                        return;
                    }
                } else {
                    processBodyBytes(reinterpret_cast<const uint8_t *>(buf), static_cast<size_t>(n));
                }
            } else if (n == 0) {
                if (!response_parser_.isComplete()) {
                    fail(502, "Upstream closed connection before sending headers");
                    return;
                }
                const auto& head = response_parser_.head();

                if (head.content_length.has_value() && body_bytes_received_ < *head.content_length) {
                    fail(502, "Upstream closed connection prematurely");
                    return;
                }
                complete();
                return;
            } else {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                fail(502, "Upstream recv error: " + std::string(std::strerror(errno)));
                return;
            }
        }
    }

    void UpstreamSession::processBodyBytes(const uint8_t* data, size_t len) {
        const auto& head = response_parser_.head();

        size_t to_take = len;
        if (head.content_length.has_value()) {
            const size_t expected = *head.content_length;
            const size_t remaining = (expected > body_bytes_received_) ? (expected - body_bytes_received_) : 0;
            to_take = std::min(len, remaining);
        }

        if (to_take > 0) {
            body_bytes_received_ += to_take;
            if (callbacks_.on_body_chunk) {
                callbacks_.on_body_chunk(std::vector<uint8_t>(data, data + to_take));
            }
            if (state_ == State::Finished) {
                return;
            }
        }

        if (head.content_length.has_value() && body_bytes_received_ >= *head.content_length) {
            complete();
        }
    }

    void UpstreamSession::updateSocketEvents() {
        if (!socket_.valid()) {
            return;
        }
        short events = 0;
        if (!read_paused_) {
            events |= POLLIN;
        }
        if (write_offset_ < write_buffer_.size()) {
            events |= POLLOUT;
        }
        event_loop_.updateFd(socket_.fd(), events);
    }

    void UpstreamSession::resetLastActivity() noexcept {
        last_activity_ = EventLoop::Clock::now();
    }

    void UpstreamSession::addScheduleWatchdogTimer() {
        std::weak_ptr<UpstreamSession> weak_self = shared_from_this();
        event_loop_.runAfter(std::chrono::seconds(1), [weak_self]() {
            auto self = weak_self.lock();
            if (!self || self->state_ == State::Finished) {
                return;
            }

            if (EventLoop::Clock::now() - self->last_activity_ >= kIdleTimeout) {
                self->fail(504, "Upstream gateway timeout");
                return;
            }
            self->addScheduleWatchdogTimer();
        });
    }

    void UpstreamSession::cleanupSocket() {
        if (socket_.valid()) {
            event_loop_.removeFd(socket_.fd());
            socket_.close();
        }
    }

    void UpstreamSession::complete() {
        if (state_ == State::Finished) {
            return;
        }
        state_ = State::Finished;
        cleanupSocket();

        auto cbs = std::move(callbacks_);
        callbacks_ = Callbacks{};
        auto keepalive = std::move(self_keepalive_);

        if (cbs.on_complete) {
            cbs.on_complete();
        }
    }

    void UpstreamSession::fail(int status_code, const std::string& reason) {
        if (state_ == State::Finished) {
            return;
        }
        const int fd = socket_.valid() ? socket_.fd() : -1;
        core::Logger::instance().error(reason, fd, request_.canonical_url);

        state_ = State::Finished;
        cleanupSocket();

        auto cbs = std::move(callbacks_);
        callbacks_ = Callbacks{};
        auto keepalive = std::move(self_keepalive_);

        if (cbs.on_error) {
            cbs.on_error(status_code, reason);
        }
    }
}
