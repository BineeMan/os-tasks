#include "net/DnsResolver.hpp"

#include <algorithm>
#include <cstring>
#include <netdb.h>

namespace proxy::net {
    DnsResolver::DnsResolver(size_t worker_count) {
        const size_t count = std::max<size_t>(1, worker_count);
        workers_.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            workers_.emplace_back([this]() { workerLoop(); });
        }
    }

    DnsResolver::~DnsResolver() {
        stop();
    }

    void DnsResolver::stop() {
        {
            std::lock_guard lock(mutex_);
            if (stopping_) {
                return;
            }
            stopping_ = true;
        }
        cv_.notify_all();
        for (auto& t: workers_) {
            if (t.joinable()) {
                t.join();
            }
        }
        workers_.clear();
    }

    void DnsResolver::resolveAsync(std::string host,
                                   uint16_t port,
                                   EventLoop& target_loop,
                                   ResolveCallback callback) {
        bool is_stopping = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                is_stopping = true;
            } else {
                queue_.push(Task {
                    .host = std::move(host),
                    .port = port,
                    .target_event_loop = &target_loop,
                    .callback = std::move(callback)
                });
            }
        }

        if (is_stopping) {
            if (callback) {
                DnsResult dns_result;
                dns_result.success = false;
                dns_result.error_message = "DNS resolver is shutting down";
                target_loop.post([cb = std::move(callback), res = std::move(dns_result)]() mutable {
                    cb(std::move(res));
                });
            }
            return;
        }

        cv_.notify_one();
    }

    void DnsResolver::workerLoop() {
        while (true) {
            Task task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) {
                    return;
                }
                task = std::move(queue_.front());
                queue_.pop();
            }

            DnsResult res = resolve(task.host, task.port);
            if (task.target_event_loop && task.callback) {
                task.target_event_loop->post([cb = std::move(task.callback), r = std::move(res)]() mutable {
                    cb(std::move(r));
                });
            }
        }
    }

    void DnsResolver::sortIpv4First(std::vector<ResolvedEndpoint>& endpoints) {
        std::stable_sort(endpoints.begin(), endpoints.end(),
                         [](const ResolvedEndpoint& a, const ResolvedEndpoint& b) {
                             return (a.family == AF_INET) && (b.family != AF_INET);
                         });
    }

    DnsResult DnsResolver::resolve(const std::string& host, uint16_t port) {
        DnsResult result;

        addrinfo addr_info{};
        addr_info.ai_family = AF_UNSPEC; // IPv4 или IPv6
        addr_info.ai_socktype = SOCK_STREAM; // потоковые сокеты (TCP)
        addr_info.ai_protocol = IPPROTO_TCP; // протокол TCP

        const std::string port_str = std::to_string(port);
        addrinfo* raw_list = nullptr;

        int rc = ::getaddrinfo(host.c_str(), port_str.c_str(), &addr_info, &raw_list);
        if (rc != 0) {
            result.success = false;
            result.error_message = "DNS resolution failed for '" + host + "': " + ::gai_strerror(rc);
            return result;
        }

        for (addrinfo* rp = raw_list; rp != nullptr; rp = rp->ai_next) {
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

        sortIpv4First(result.endpoints);

        if (result.endpoints.empty()) {
            result.success = false;
            result.error_message = "No usable addresses resolved for '" + host + "'";
        } else {
            result.success = true;
        }

        return result;
    }
}
