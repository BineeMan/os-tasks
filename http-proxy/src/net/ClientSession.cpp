#include "net/ClientSession.hpp"

#include "core/Logger.hpp"
#include "http/HttpBuilder.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/socket.h>

namespace proxy::net {
    ClientSession::ClientSession(EventLoop& client_loop,
                                 EventLoop& upstream_loop,
                                 DnsResolver& dns_resolver,
                                 cache::CacheManager& cache_manager,
                                 Socket client_sock,
                                 std::string client_addr,
                                 std::function<void()> on_closed,
                                 UpstreamCreatedCallback on_upstream_created)
        : client_loop_(client_loop),
          upstream_loop_(upstream_loop),
          dns_resolver_(dns_resolver),
          cache_manager_(cache_manager),
          client_sock_(std::move(client_sock)),
          client_addr_(std::move(client_addr)),
          on_closed_(std::move(on_closed)),
          on_upstream_created_(std::move(on_upstream_created)) {
    }

    ClientSession::~ClientSession() {
        if (client_sock_.valid()) {
            client_sock_.close();
        }
    }

    void ClientSession::start() {
        if (!client_sock_.valid() || state_ == State::Closed) {
            return;
        }

        core::Logger::instance().debug("Client session started from " + client_addr_, client_sock_.fd());

        std::weak_ptr weak_self = shared_from_this();
        client_loop_.addFd(client_sock_.fd(), POLLIN, [weak_self](short revents) {
            if (auto self = weak_self.lock()) {
                self->handleClientEvent(revents);
            }
        });
    }

    void ClientSession::forceClose() {
        closeSession();
    }

    void ClientSession::detachFromCache() {
        if (cache_entry_) {
            if (cache_subscriber_id_ != 0) {
                cache_entry_->unsubscribe(cache_subscriber_id_);
                cache_subscriber_id_ = 0;
            }
            cache_entry_->releaseReader();
            cache_entry_.reset();
        }
    }

    void ClientSession::closeSession() {
        if (state_ == State::Closed) {
            return;
        }
        state_ = State::Closed;

        // Detach from cache WITHOUT cancelling upstream fetch for other readers
        detachFromCache();

        if (client_sock_.valid()) {
            core::Logger::instance().debug("Closing client session",
                                           client_sock_.fd(),
                                           http_request_parser_.get_request().canonical_url);
            client_loop_.removeFd(client_sock_.fd());
            client_sock_.close();
        }

        auto cb = std::move(on_closed_);
        on_closed_ = nullptr;
        if (cb) {
            cb();
        }
    }

    void ClientSession::sendErrorAndClose(int status_code, const std::string& details) {
        if (state_ == State::Closed) {
            return;
        }

        const int fd = client_sock_.valid() ? client_sock_.fd() : -1;
        const std::string& url = http_request_parser_.get_request().canonical_url;

        if (status_code >= 500) {
            core::Logger::instance().error("Responding " + std::to_string(status_code) + ": " + details, fd, url);
        } else {
            core::Logger::instance().warn("Responding " + std::to_string(status_code) + ": " + details, fd, url);
        }

        detachFromCache();

        state_ = State::SendingError;
        out_queue_.clear();
        front_out_offset_ = 0;
        queued_out_bytes_ = 0;

        std::string raw_resp = http::HttpBuilder::buildErrorResponse(status_code, details);
        std::vector<uint8_t> bytes(raw_resp.begin(), raw_resp.end());
        enqueueClientOutput(std::move(bytes));
        updateClientPollEvents();
    }

    void ClientSession::enqueueClientOutput(std::vector<uint8_t>&& data) {
        if (data.empty() || state_ == State::Closed) {
            return;
        }
        queued_out_bytes_ += data.size();
        out_queue_.push_back(std::move(data));

        updateClientPollEvents();
    }

    void ClientSession::updateClientPollEvents() {
        if (!client_sock_.valid() || state_ == State::Closed) {
            return;
        }

        short events = 0;
        if (state_ == State::ReadingRequestHeaders) {
            events |= POLLIN;
        }
        if (!out_queue_.empty()) {
            events |= POLLOUT;
        }
        client_loop_.updateFd(client_sock_.fd(), events);
    }

    void ClientSession::handleClientEvent(short revents) {
        if (state_ == State::Closed) {
            return;
        }

        if (revents & POLLOUT) {
            handleClientWrite();
            if (state_ == State::Closed) {
                return;
            }
        }

        if (revents & (POLLIN | POLLHUP | POLLERR)) {
            if (state_ == State::ReadingRequestHeaders) {
                handleClientRead();
            } else if (revents & (POLLHUP | POLLERR)) {
                closeSession();
            }
        }
    }

    void ClientSession::handleClientRead() {
        constexpr size_t buf_size = 16384; // 16 КБ
        uint8_t buf[buf_size];

        while (state_ == State::ReadingRequestHeaders) {
            const ssize_t n = ::recv(client_sock_.fd(), buf, buf_size, 0);
            if (n > 0) {
                const http::ParseResult res = http_request_parser_.feed(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));

                if (res == http::ParseResult::Incomplete) {
                    continue;
                }
                if (res == http::ParseResult::Complete) {
                    startCachedGet();
                    return;
                }

                sendErrorAndClose(400, "Bad Request");
                return;
            } else if (n == 0) {
                closeSession();
                return;
            } else {
                if (errno == EINTR) {
                    continue;
                }
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                closeSession();
                return;
            }
        }
    }

    void ClientSession::startCachedGet() {
        state_ = State::WritingResponse;
        updateClientPollEvents();

        try {
            const auto& req = http_request_parser_.get_request();
            auto lookup_result = cache_manager_.acquireOrCreate(req.canonical_url);
            cache_entry_ = std::move(lookup_result.cache_data);

            std::weak_ptr weak_self = shared_from_this();
            cache_subscriber_id_ = cache_entry_->subscribe(&client_loop_, [weak_self]() {
                if (auto self = weak_self.lock()) {
                    self->onCacheUpdated();
                }
            });

            if (lookup_result.is_leader) {
                std::string serialized_req = http_request_parser_.serializeForUpstream();
                auto cache_entry_ptr = cache_entry_;
                http::HttpRequest req_copy = req;
                auto on_created = on_upstream_created_;
                EventLoop* up_loop_ptr = &upstream_loop_;
                DnsResolver* dns_ptr = &dns_resolver_;

                upstream_loop_.post([up_loop_ptr, dns_ptr, cache_entry_ptr, req_copy = std::move(req_copy),
                    serialized_req = std::move(serialized_req),
                    on_created = std::move(on_created)
                    ] () mutable {
                        UpstreamSession::Callbacks callbacks;
                        callbacks.on_headers = [cache_entry_ptr] (const http::HttpResponseHead& head, const std::string& headers) {
                            cache_entry_ptr->onUpstreamHeaders(head, headers);
                        };
                        callbacks.on_body_chunk = [cache_entry_ptr](std::vector<uint8_t>&& chunk) {
                            cache_entry_ptr->appendBodyChunk(std::move(chunk));
                        };
                        callbacks.on_complete = [cache_entry_ptr]() {
                            cache_entry_ptr->markComplete();
                        };
                        callbacks.on_error = [cache_entry_ptr](int code, const std::string& reason) {
                            cache_entry_ptr->markError(code, reason);
                        };

                        auto upstream = std::make_shared<UpstreamSession>(
                            *up_loop_ptr,
                            *dns_ptr,
                            std::move(req_copy),
                            std::move(serialized_req),
                            std::move(callbacks)
                        );

                        if (on_created) {
                            on_created(upstream);
                        }

                        std::weak_ptr<UpstreamSession> session_ptr = upstream;
                        cache_entry_ptr->setUpstreamPauseCallback([session_ptr, up_loop_ptr](bool paused) {
                            up_loop_ptr->post([session_ptr, paused]() {
                                if (auto up = session_ptr.lock()) {
                                    up->setReadPaused(paused);
                                }
                            });
                        });
                        cache_entry_ptr->setUpstreamCancelCallback([session_ptr, up_loop_ptr]() {
                            up_loop_ptr->post([session_ptr]() {
                                if (auto up = session_ptr.lock()) {
                                    up->cancel();
                                }
                            });
                        });

                        upstream->start();
                    });
            }

            onCacheUpdated();
        } catch (const std::exception& ex) {
            sendErrorAndClose(500, std::string("Internal server error: ") + ex.what());
        }
    }

    void ClientSession::onCacheUpdated() {
        if (!cache_entry_ || state_ == State::Closed || state_ == State::SendingError) {
            return;
        }

        if (!response_headers_sent_) {
            auto hdrs_opt = cache_entry_->getHeadersIfReady();
            if (hdrs_opt.has_value()) {
                response_headers_sent_ = true;
                std::vector<uint8_t> hdr_bytes(hdrs_opt->begin(), hdrs_opt->end());
                enqueueClientOutput(std::move(hdr_bytes));
            }
        }

        while (queued_out_bytes_ < kHighWatermarkBytes && !cache_eof_reached_) {
            const size_t budget = kHighWatermarkBytes - queued_out_bytes_;
            auto read_res = cache_entry_->readFrom(cache_read_offset_, budget);

            if (read_res.has_error) {
                if (!response_headers_sent_) {
                    sendErrorAndClose(read_res.error_code, read_res.error_reason);
                } else {
                    closeSession();
                }
                return;
            }

            if (!read_res.bytes.empty()) {
                cache_read_offset_ += read_res.bytes.size();
                enqueueClientOutput(std::move(read_res.bytes));
            }

            if (read_res.eof) {
                cache_eof_reached_ = true;
                break;
            }

            if (read_res.bytes.empty()) {
                break;
            }
        }

        const bool paused = (queued_out_bytes_ >= kHighWatermarkBytes); // Превысили лимит
        cache_entry_->updateSubscriberOffset(cache_subscriber_id_, cache_read_offset_, paused);

        if (cache_eof_reached_) {
            detachFromCache();
            if (out_queue_.empty()) {
                closeSession();
            } else {
                updateClientPollEvents();
            }
        }
    }

    void ClientSession::handleClientWrite() {
        while (!out_queue_.empty()) {
            const auto& front = out_queue_.front();
            const uint8_t* ptr = front.data() + front_out_offset_;
            const size_t rem = front.size() - front_out_offset_;

            ssize_t n = ::send(client_sock_.fd(), ptr, rem, MSG_NOSIGNAL);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                }
                if (errno == EINTR) {
                    continue;
                }
                core::Logger::instance().debug(
                    std::string("Client disconnected during write: ") + std::strerror(errno),
                    client_sock_.fd(),
                    http_request_parser_.get_request().canonical_url);
                closeSession();
                return;
            }

            if (n > 0) {
                const size_t sent = static_cast<size_t>(n);
                front_out_offset_ += sent;
                queued_out_bytes_ -= sent;
                if (front_out_offset_ >= front.size()) {
                    out_queue_.pop_front();
                    front_out_offset_ = 0;
                }
            }
        }

        if (queued_out_bytes_ <= kLowWatermarkBytes) {
            if (cache_entry_ && !cache_eof_reached_) {
                onCacheUpdated();
                if (state_ == State::Closed) {
                    return;
                }
            }
        }

        const bool stream_done = cache_eof_reached_;
        if (out_queue_.empty() && (state_ == State::SendingError || stream_done)) {
            closeSession();
            return;
        }

        updateClientPollEvents();
    }
}
