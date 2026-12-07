#pragma once

#include "net/EventLoop.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <vector>

namespace proxy::net {
    struct ResolvedEndpoint {
        int family = AF_UNSPEC;
        int socktype = SOCK_STREAM;
        int protocol = 0;
        sockaddr_storage addr{};
        socklen_t addrlen = 0;
    };

    struct DnsResult {
        bool success = false;
        std::string error_message;
        std::vector<ResolvedEndpoint> endpoints;
    };

    class DnsResolver {
    public:
        using ResolveCallback = std::function<void(DnsResult)>;

        explicit DnsResolver(size_t worker_count = 4);

        ~DnsResolver();

        DnsResolver(const DnsResolver &) = delete;

        DnsResolver &operator=(const DnsResolver &) = delete;

        void stop();

        void resolveAsync(std::string host,
                          uint16_t port,
                          EventLoop &target_loop,
                          ResolveCallback callback);

        static DnsResult resolve(const std::string &host, uint16_t port);

    private:
        struct Task {
            std::string host;
            uint16_t port = 80;
            EventLoop *target_event_loop = nullptr;
            ResolveCallback callback;
        };

        void workerLoop();

        static void sortIpv4First(std::vector<ResolvedEndpoint> &endpoints);

        std::mutex mutex_;
        std::condition_variable cv_;
        std::queue<Task> queue_;
        bool stopping_ = false;
        std::vector<std::thread> workers_;
    };
}
