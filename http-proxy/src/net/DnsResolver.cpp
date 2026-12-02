#include "net/DnsResolver.hpp"

#include <cstring>
#include <netdb.h>
#include <algorithm>

namespace proxy::net {
    DnsResolver::DnsResolver(size_t num_threads) {
        workers_.reserve(num_threads);
        for (size_t i = 0; i < num_threads; ++i) {
            workers_.emplace_back([this]() { workerLoop(); });
        }
    }

    DnsResolver::~DnsResolver() {
        stop();
    }

    void DnsResolver::stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                return;
            }
            stopping_ = true;
            // Drain pending jobs without executing them
            std::queue<Job> empty;
            queue_.swap(empty);
        }
        cv_.notify_all();

        for (auto &t: workers_) {
            if (t.joinable()) {
                t.join();
            }
        }
    }

    void DnsResolver::resolve(std::string host,
                              uint16_t port,
                              CancelToken cancel_token,
                              Callback cb) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                return;
            }
            queue_.push(Job{std::move(host), port, std::move(cancel_token), std::move(cb)});
        }
        cv_.notify_one();
    }

    void DnsResolver::workerLoop() {
        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                if (stopping_) {
                    return;
                }
                job = std::move(queue_.front());
                queue_.pop();
            }

            if (job.cancel_token && job.cancel_token->load(std::memory_order_acquire)) {
                continue;
            }

            DnsResult res = performGetAddrInfo(job.host, job.port);

            if (job.cancel_token && job.cancel_token->load(std::memory_order_acquire)) {
                continue;
            }

            if (job.callback) {
                job.callback(std::move(res));
            }
        }
    }

    DnsResult DnsResolver::performGetAddrInfo(const std::string &host, uint16_t port) {
        DnsResult result;

        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        const std::string port_str = std::to_string(port);
        addrinfo *raw_list = nullptr;

        int rc = ::getaddrinfo(host.c_str(), port_str.c_str(), &hints, &raw_list);
        if (rc != 0) {
            result.success = false;
            result.error_message = std::string("DNS resolution failed for '") + host +
                                   "': " + ::gai_strerror(rc);
            return result;
        }

        for (addrinfo *rp = raw_list; rp != nullptr; rp = rp->ai_next) {
            if (rp->ai_addr == nullptr || rp->ai_addrlen > sizeof(sockaddr_storage)) {
                continue;
            }
            ResolvedEndpoint ep;
            ep.family = rp->ai_family;
            ep.socktype = rp->ai_socktype;
            ep.protocol = rp->ai_protocol;
            ep.addrlen = rp->ai_addrlen;
            std::memcpy(&ep.addr, rp->ai_addr, rp->ai_addrlen);
            result.endpoints.push_back(ep);
        }

        ::freeaddrinfo(raw_list);

        std::stable_sort(result.endpoints.begin(), result.endpoints.end(),
                         [](const ResolvedEndpoint &a, const ResolvedEndpoint &b) {
                             return (a.family == AF_INET) && (b.family != AF_INET);
                         });

        if (result.endpoints.empty()) {
            result.success = false;
            result.error_message = "No usable addresses resolved for '" + host + "'";
        } else {
            result.success = true;
        }

        return result;
    }
}
