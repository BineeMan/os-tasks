#pragma once

#include "http/HttpParser.hpp"
#include "http/HttpTypes.hpp"
#include "net/DnsResolver.hpp"
#include "net/EventLoop.hpp"
#include "net/Socket.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace proxy::net {

class UpstreamSession : public std::enable_shared_from_this<UpstreamSession> {
public:
    static constexpr auto kIoTimeout = std::chrono::seconds(10); // 504 Gateway Timeout threshold

    struct Callbacks {
        std::function<void(const http::HttpResponseHead&, const std::string& serialized_headers)> on_headers;
        std::function<void(std::vector<uint8_t>&& chunk)> on_body_chunk;
        std::function<void()> on_complete;
        std::function<void(int status_code, const std::string& reason)> on_error;
    };

    UpstreamSession(EventLoop& loop,
                    DnsResolver& resolver,
                    http::HttpRequest request,
                    std::string serialized_request_headers,
                    Callbacks callbacks);

    ~UpstreamSession();

    UpstreamSession(const UpstreamSession&) = delete;
    UpstreamSession& operator=(const UpstreamSession&) = delete;

    void start();
    void appendRequestBody(std::vector<uint8_t>&& chunk);
    void setReadPaused(bool paused);
    void cancel();

private:
    enum class State {
        Init,
        ResolvingDns,
        Connecting,
        ActiveIo,
        Finished
    };

    void scheduleWatchdog();
    void touchActivity();
    void tryConnectNextEndpoint();
    void handleSocketEvent(short revents);
    void handleConnectCompletion();
    void handleWrite();
    void handleRead();
    void processIncomingBytes(const uint8_t* data, size_t len);
    void updatePollEvents();
    void fail(int status_code, const std::string& reason);
    void succeed();
    void cleanupSocket();

    EventLoop& loop_;
    DnsResolver& resolver_;
    http::HttpRequest request_;
    Callbacks callbacks_;

    State state_ = State::Init;
    DnsResolver::CancelToken dns_cancel_token_;
    std::vector<ResolvedEndpoint> endpoints_;
    size_t next_endpoint_idx_ = 0;

    Socket sock_;
    bool connect_in_progress_ = false;
    bool read_paused_ = false;

    std::deque<std::vector<uint8_t>> write_queue_;
    size_t front_write_offset_ = 0;

    http::HttpResponseParser response_parser_;
    http::ChunkedDecoder chunked_decoder_;
    size_t body_bytes_received_ = 0;

    EventLoop::Clock::time_point last_activity_;
    bool watchdog_scheduled_ = false;
    
    std::shared_ptr<UpstreamSession> self_keepalive_;
};

} // namespace proxy::net