#pragma once

#include "cache/CacheGCWorker.hpp"
#include "cache/CacheManager.hpp"
#include "core/Config.hpp"
#include "core/SignalHandler.hpp"
#include "net/ClientSession.hpp"
#include "net/EventLoop.hpp"
#include "net/Socket.hpp"
#include "net/UpstreamSession.hpp"
#include "net/DnsResolver.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace proxy::core {
    class ProxyServer {
    public:
        explicit ProxyServer(const Config &config);

        ~ProxyServer();

        ProxyServer(const ProxyServer &) = delete;

        ProxyServer &operator=(const ProxyServer &) = delete;

        void run();

    private:
        void handleAccept();

        void rejectWith503(net::Socket client_sock, const std::string &client_addr);

        void registerSession(size_t worker_idx, const std::shared_ptr<net::ClientSession> &session);

        void unregisterSession(size_t worker_idx, const std::shared_ptr<net::ClientSession> &session);

        void registerUpstream(const std::shared_ptr<net::UpstreamSession> &upstream);

        void gracefulShutdown();

        Config config_;
        SignalHandler signal_handler_;
        net::EventLoop acceptor_event_loop_;
        net::Socket listener_socket_;

        cache::CacheManager cache_manager_;
        cache::CacheGCWorker cache_gc_worker_;

        net::EventLoop upstream_loop_;
        std::thread upstream_thread_;

        std::vector<std::unique_ptr<net::EventLoop> > client_worker_loops_;
        std::vector<std::thread> client_worker_threads_;

        std::atomic<size_t> next_worker_{0};
        std::atomic<size_t> active_sessions_count_{0};
        std::atomic<bool> shutting_down_{false};

        std::mutex sessions_mutex_;
        std::condition_variable sessions_drained_cv_;
        std::vector<std::unordered_set<std::shared_ptr<net::ClientSession> > > worker_sessions_;

        std::mutex upstream_sessions_mutex_;
        std::vector<std::weak_ptr<net::UpstreamSession> > active_upstreams_;
        net::DnsResolver dns_resolver_{4};


    };
}
