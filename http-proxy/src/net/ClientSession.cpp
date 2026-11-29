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
                             DnsResolver& resolver,
                             cache::CacheManager& cache_manager,
                             Socket client_sock,
                             std::string client_addr,
                             std::function<void()> on_closed,
                             UpstreamCreatedCallback on_upstream_created)
    : loop_(client_loop),
      upstream_loop_(upstream_loop),
      resolver_(resolver),
      cache_manager_(cache_manager),
      client_sock_(std::move(client_sock)),
      client_addr_(std::move(client_addr)),
      on_closed_(std::move(on_closed)),
      on_upstream_created_(std::move(on_upstream_created)) {}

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

    std::weak_ptr<ClientSession> weak_self = shared_from_this();
    loop_.addFd(client_sock_.fd(), POLLIN, [weak_self](short revents) {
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
        if (cache_sub_id_ != 0) {
            cache_entry_->unsubscribe(cache_sub_id_);
            cache_sub_id_ = 0;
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

    if (direct_upstream_) {
        direct_upstream_->cancel();
        direct_upstream_.reset();
    }

    if (client_sock_.valid()) {
        core::Logger::instance().debug("Closing client session",
                                       client_sock_.fd(),
                                       request_parser_.request().canonical_url);
        loop_.removeFd(client_sock_.fd());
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
    const std::string& url = request_parser_.request().canonical_url;

    if (status_code >= 500) {
        core::Logger::instance().error("Responding " + std::to_string(status_code) + ": " + details, fd, url);
    } else {
        core::Logger::instance().warn("Responding " + std::to_string(status_code) + ": " + details, fd, url);
    }

    detachFromCache();

    if (direct_upstream_) {
        direct_upstream_->cancel();
        direct_upstream_.reset();
    }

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

    if (direct_upstream_ && queued_out_bytes_ >= kHighWatermarkBytes) {
        direct_upstream_->setReadPaused(true);
    }
    updateClientPollEvents();
}

void ClientSession::updateClientPollEvents() {
    if (!client_sock_.valid() || state_ == State::Closed) {
        return;
    }

    short events = 0;
    if (state_ == State::ReadingRequestHeaders || state_ == State::ForwardingRequestBody) {
        events |= POLLIN;
    }
    if (!out_queue_.empty()) {
        events |= POLLOUT;
    }
    loop_.updateFd(client_sock_.fd(), events);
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
        if (state_ == State::ReadingRequestHeaders || state_ == State::ForwardingRequestBody) {
            handleClientRead();
        } else if (revents & (POLLHUP | POLLERR)) {
            closeSession();
        }
    }
}

void ClientSession::handleClientRead() {
    uint8_t buf[16384];

    while (state_ == State::ReadingRequestHeaders || state_ == State::ForwardingRequestBody) {
        ssize_t n = ::recv(client_sock_.fd(), buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            core::Logger::instance().warn(std::string("Client recv error: ") + std::strerror(errno),
                                          client_sock_.fd(),
                                          request_parser_.request().canonical_url);
            closeSession();
            return;
        }

        if (n == 0) {
            closeSession();
            return;
        }

        if (state_ == State::ReadingRequestHeaders) {
            http::ParseResult res = request_parser_.feed(buf, static_cast<size_t>(n));
            if (res == http::ParseResult::NeedMoreData) {
                continue;
            }
            if (res != http::ParseResult::Complete) {
                sendErrorAndClose(400, "Invalid HTTP request syntax or headers exceed 16 KB limit.");
                return;
            }

            const auto& req = request_parser_.request();
            core::Logger::instance().info(
                req.method_str + " " + req.canonical_url,
                client_sock_.fd(),
                req.canonical_url);

            if (req.method == http::HttpMethod::GET) {
                request_parser_.clearBodyRemainder();
                state_ = State::StreamingResponse;
                updateClientPollEvents();
                startCachedGet();
                return;
            }

            // Non-GET methods (POST, PUT, DELETE, HEAD) bypass cache
            startDirectUpstream();
            if (state_ == State::Closed || state_ == State::SendingError) {
                return;
            }

            const size_t expected_body = req.content_length.value_or(0);
            const auto& rem = request_parser_.bodyRemainder();
            if (expected_body > 0 && !rem.empty()) {
                size_t to_send = std::min(expected_body, rem.size());
                std::vector<uint8_t> body_chunk(rem.begin(), rem.begin() + static_cast<std::ptrdiff_t>(to_send));
                request_body_forwarded_ += to_send;
                if (direct_upstream_) {
                    direct_upstream_->appendRequestBody(std::move(body_chunk));
                }
            }
            request_parser_.clearBodyRemainder();

            if (request_body_forwarded_ >= expected_body) {
                state_ = State::StreamingResponse;
                updateClientPollEvents();
                break;
            } else {
                state_ = State::ForwardingRequestBody;
                updateClientPollEvents();
            }
        } else if (state_ == State::ForwardingRequestBody) {
            const size_t expected_body = request_parser_.request().content_length.value_or(0);
            const size_t remaining = (expected_body > request_body_forwarded_)
                                         ? (expected_body - request_body_forwarded_)
                                         : 0;
            const size_t to_send = std::min(remaining, static_cast<size_t>(n));
            if (to_send > 0) {
                std::vector<uint8_t> chunk(buf, buf + to_send);
                request_body_forwarded_ += to_send;
                if (direct_upstream_) {
                    direct_upstream_->appendRequestBody(std::move(chunk));
                }
            }

            if (request_body_forwarded_ >= expected_body) {
                state_ = State::StreamingResponse;
                updateClientPollEvents();
                break;
            }
        }
    }
}

void ClientSession::startCachedGet() {
    const auto& req = request_parser_.request();
    auto lookup = cache_manager_.acquireOrCreate(req.canonical_url);
    cache_entry_ = std::move(lookup.entry);

    std::weak_ptr<ClientSession> weak_self = shared_from_this();
    cache_sub_id_ = cache_entry_->subscribe(&loop_, [weak_self]() {
        if (auto self = weak_self.lock()) {
            self->onCacheUpdated();
        }
    });

    if (lookup.is_leader) {
        std::string serialized_req = request_parser_.serializeForUpstream();
        auto entry_ptr = cache_entry_;
        http::HttpRequest req_copy = req;
        auto on_created = on_upstream_created_;

        upstream_loop_.post([this, entry_ptr, req_copy = std::move(req_copy),
                             serialized_req = std::move(serialized_req),
                             on_created = std::move(on_created)]() mutable {
            UpstreamSession::Callbacks cbs;
            cbs.on_headers = [entry_ptr](const http::HttpResponseHead& head, const std::string& hdrs) {
                entry_ptr->onUpstreamHeaders(head, hdrs);
            };
            cbs.on_body_chunk = [entry_ptr](std::vector<uint8_t>&& chunk) {
                entry_ptr->appendBodyChunk(std::move(chunk));
            };
            cbs.on_complete = [entry_ptr]() {
                entry_ptr->markComplete();
            };
            cbs.on_error = [entry_ptr](int code, const std::string& reason) {
                entry_ptr->markError(code, reason);
            };

            auto upstream = std::make_shared<UpstreamSession>(
                upstream_loop_,
                resolver_,
                std::move(req_copy),
                std::move(serialized_req),
                std::move(cbs));

            if (on_created) {
                on_created(upstream);
            }

            std::weak_ptr<UpstreamSession> weak_up = upstream;
            EventLoop* up_loop_ptr = &upstream_loop_;
            entry_ptr->setUpstreamPauseCallback([weak_up, up_loop_ptr](bool paused) {
                up_loop_ptr->post([weak_up, paused]() {
                    if (auto up = weak_up.lock()) {
                        up->setReadPaused(paused);
                    }
                });
            });

            upstream->start();
        });
    }

    onCacheUpdated();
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

    const bool paused = (queued_out_bytes_ >= kHighWatermarkBytes);
    cache_entry_->updateSubscriberOffset(cache_sub_id_, cache_read_offset_, paused);

    if (cache_eof_reached_) {
        detachFromCache();
        if (out_queue_.empty()) {
            closeSession();
        } else {
            updateClientPollEvents();
        }
    }
}

void ClientSession::startDirectUpstream() {
    std::string serialized_req = request_parser_.serializeForUpstream();
    std::weak_ptr<ClientSession> weak_self = shared_from_this();

    UpstreamSession::Callbacks cbs;
    cbs.on_headers = [weak_self](const http::HttpResponseHead& head, const std::string& serialized_headers) {
        auto self = weak_self.lock();
        if (!self || self->state_ == State::Closed || self->state_ == State::SendingError) {
            return;
        }
        self->response_headers_sent_ = true;
        core::Logger::instance().debug(
            "Direct upstream status " + std::to_string(head.status_code) + " " + head.reason_phrase,
            self->client_sock_.fd(),
            self->request_parser_.request().canonical_url);

        std::vector<uint8_t> hdr_bytes(serialized_headers.begin(), serialized_headers.end());
        self->enqueueClientOutput(std::move(hdr_bytes));
    };

    cbs.on_body_chunk = [weak_self](std::vector<uint8_t>&& chunk) {
        auto self = weak_self.lock();
        if (!self || self->state_ == State::Closed || self->state_ == State::SendingError) {
            return;
        }
        self->enqueueClientOutput(std::move(chunk));
    };

    cbs.on_complete = [weak_self]() {
        auto self = weak_self.lock();
        if (!self || self->state_ == State::Closed || self->state_ == State::SendingError) {
            return;
        }
        self->direct_upstream_finished_ = true;
        self->direct_upstream_.reset();
        if (self->out_queue_.empty()) {
            self->closeSession();
        } else {
            self->updateClientPollEvents();
        }
    };

    cbs.on_error = [weak_self](int status_code, const std::string& reason) {
        auto self = weak_self.lock();
        if (!self || self->state_ == State::Closed || self->state_ == State::SendingError) {
            return;
        }
        self->direct_upstream_.reset();
        if (!self->response_headers_sent_) {
            self->sendErrorAndClose(status_code, reason);
        } else {
            self->closeSession();
        }
    };

    direct_upstream_ = std::make_shared<UpstreamSession>(
        loop_,
        resolver_,
        request_parser_.request(),
        std::move(serialized_req),
        std::move(cbs));
    direct_upstream_->start();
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
                request_parser_.request().canonical_url);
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
        if (direct_upstream_) {
            direct_upstream_->setReadPaused(false);
        }
        if (cache_entry_ && !cache_eof_reached_) {
            onCacheUpdated();
            if (state_ == State::Closed) {
                return;
            }
        }
    }

    const bool stream_done = direct_upstream_finished_ || cache_eof_reached_;
    if (out_queue_.empty() && (state_ == State::SendingError || stream_done)) {
        closeSession();
        return;
    }

    updateClientPollEvents();
}

} // namespace proxy::net