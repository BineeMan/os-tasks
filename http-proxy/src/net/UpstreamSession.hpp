#pragma once

#include "http/HttpParser.hpp"
#include "http/HttpTypes.hpp"
#include "net/DnsResolver.hpp"
#include "net/EventLoop.hpp"
#include "net/Socket.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace proxy::net {

class UpstreamSession : public std::enable_shared_from_this<UpstreamSession> {
public:
    struct Callbacks {
        std::function<void(const http::HttpResponseHead& head, const std::string& serialized_headers)> on_headers;
        std::function<void(std::vector<uint8_t>&& chunk)> on_body_chunk;
        std::function<void()> on_complete;
        std::function<void(int status_code, const std::string& reason)> on_error;
    };

    static constexpr auto kIdleTimeout = std::chrono::seconds(10);

    UpstreamSession(EventLoop& loop,
                    DnsResolver& dns_resolver,
                    http::HttpRequest request,
                    std::string serialized_request,
                    Callbacks callbacks);
    ~UpstreamSession();

    UpstreamSession(const UpstreamSession&) = delete;
    UpstreamSession& operator=(const UpstreamSession&) = delete;

    void start();
    void cancel();
    void setReadPaused(bool paused);

private:
    enum class State {
        Init,
        ResolvingDns,
        Connecting,
        ActiveIo,
        Finished
    };

    void onDnsResolved(DnsResult dns);
    void tryConnectNextEndpoint();
    void onConnected();
    void handleSocketEvent(short revents);
    void handleWrite();
    void handleRead();
    void processBodyBytes(const uint8_t* data, size_t len);
    void updateSocketEvents();

    void resetLastActivity() noexcept;
    void addScheduleWatchdogTimer();
    void cleanupSocket();

    void complete();
    void fail(int status_code, const std::string& reason);

    EventLoop& event_loop_;
    DnsResolver& dns_resolver_;
    http::HttpRequest request_;
    Callbacks callbacks_;

    State state_ = State::Init;
    std::vector<ResolvedEndpoint> endpoints_;
    size_t next_endpoint_idx_ = 0;

    Socket socket_;
    std::string write_buffer_;
    size_t write_offset_ = 0;
    bool read_paused_ = false;

    http::HttpResponseParser response_parser_;
    size_t body_bytes_received_ = 0;

    EventLoop::Clock::time_point last_activity_;
    std::shared_ptr<UpstreamSession> self_keepalive_;
};

}