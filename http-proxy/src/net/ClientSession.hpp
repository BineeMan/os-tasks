#pragma once

#include "cache/CacheEntry.hpp"
#include "cache/CacheManager.hpp"
#include "http/HttpParser.hpp"
#include "net/DnsResolver.hpp"
#include "net/EventLoop.hpp"
#include "net/Socket.hpp"
#include "net/UpstreamSession.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace proxy::net {

class ClientSession : public std::enable_shared_from_this<ClientSession> {
public:
    static constexpr size_t kHighWatermarkBytes = 256 * 1024;
    static constexpr size_t kLowWatermarkBytes  = 64 * 1024;

    using UpstreamCreatedCallback = std::function<void(const std::shared_ptr<UpstreamSession>&)>;

    ClientSession(EventLoop& client_loop,
                  EventLoop& upstream_loop,
                  DnsResolver& resolver,
                  cache::CacheManager& cache_manager,
                  Socket client_sock,
                  std::string client_addr,
                  std::function<void()> on_closed,
                  UpstreamCreatedCallback on_upstream_created = nullptr);

    ~ClientSession();

    ClientSession(const ClientSession&) = delete;
    ClientSession& operator=(const ClientSession&) = delete;

    void start();
    void forceClose();

private:
    enum class State {
        ReadingRequestHeaders,
        ForwardingRequestBody,
        StreamingResponse,
        SendingError,
        Closed
    };

    void handleClientEvent(short revents);
    void handleClientRead();
    void handleClientWrite();

    void startCachedGet();
    void onCacheUpdated();
    void detachFromCache();

    void startDirectUpstream();
    void enqueueClientOutput(std::vector<uint8_t>&& data);
    void sendErrorAndClose(int status_code, const std::string& details);
    void updateClientPollEvents();
    void closeSession();

    EventLoop& loop_;
    EventLoop& upstream_loop_;
    DnsResolver& resolver_;
    cache::CacheManager& cache_manager_;

    Socket client_sock_;
    std::string client_addr_;
    std::function<void()> on_closed_;
    UpstreamCreatedCallback on_upstream_created_;

    State state_ = State::ReadingRequestHeaders;
    http::HttpRequestParser request_parser_;
    size_t request_body_forwarded_ = 0;

    // Cached GET mode state
    std::shared_ptr<cache::CacheEntry> cache_entry_;
    uint64_t cache_sub_id_ = 0;
    size_t cache_read_offset_ = 0;
    bool cache_eof_reached_ = false;

    // Direct pass-through mode state (POST/PUT/DELETE/HEAD)
    std::shared_ptr<UpstreamSession> direct_upstream_;
    bool direct_upstream_finished_ = false;

    bool response_headers_sent_ = false;

    std::deque<std::vector<uint8_t>> out_queue_;
    size_t front_out_offset_ = 0;
    size_t queued_out_bytes_ = 0;
};

} // namespace proxy::net