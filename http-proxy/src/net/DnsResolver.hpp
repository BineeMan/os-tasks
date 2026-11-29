#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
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
        using CancelToken = std::shared_ptr<std::atomic<bool>>;
        using Callback = std::function<void(DnsResult)>;

        explicit DnsResolver(size_t num_threads = 2);
        ~DnsResolver();

        DnsResolver(const DnsResolver&) = delete;
        DnsResolver& operator=(const DnsResolver&) = delete;

        // Enqueues asynchronous DNS resolution. Callback is invoked on a DNS worker thread
        // (caller should marshal back to its EventLoop via EventLoop::post).
        void resolve(std::string host,
                     uint16_t port,
                     CancelToken cancel_token,
                     Callback cb);

        void stop();

    private:
        struct Job {
            std::string host;
            uint16_t port;
            CancelToken cancel_token;
            Callback callback;
        };

        void workerLoop();
        static DnsResult performGetAddrInfo(const std::string& host, uint16_t port);

        std::vector<std::thread> workers_;
        std::mutex mutex_;
        std::condition_variable cv_;
        std::queue<Job> queue_;
        bool stopping_ = false;
    };

}