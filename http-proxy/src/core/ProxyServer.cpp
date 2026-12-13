#include "core/ProxyServer.hpp"

#include "core/Logger.hpp"
#include "http/HttpBuilder.hpp"
#include <sys/resource.h>
#include <algorithm>
#include <csignal>
#include <sys/socket.h>

namespace proxy::core {
    ProxyServer::ProxyServer(const Config& config)
        : config_(config),
          listener_socket_(net::Socket::createTcpListener(config_.port, config_.listen_backlog)),
          cache_manager_(config_.cache_initial_size,
                         config_.cache_max_size,
                         std::chrono::seconds(config_.cache_ttl_seconds)),
          cache_gc_worker_(cache_manager_),
          worker_sessions_(config_.max_client_threads) {
        rlimit rl{};
        if (::getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY) {
            size_t safe_cap = 32;
            constexpr rlim_t kReservedFds = 64;
            if (rl.rlim_cur > kReservedFds) {
                const size_t available = rl.rlim_cur - kReservedFds;
                safe_cap = std::max(static_cast<size_t>(32), available / 2);
            }

            config_.max_active_sessions = std::min(config_.max_active_sessions, safe_cap);
        }
        cache_gc_worker_.start();

        upstream_thread_ = std::thread([this]() {
            upstream_loop_.run();
        });

        client_worker_loops_.reserve(config_.max_client_threads);
        client_worker_threads_.reserve(config_.max_client_threads);

        for (size_t i = 0; i < config_.max_client_threads; ++i) {
            auto loop = std::make_unique<net::EventLoop>();
            net::EventLoop* loop_ptr = loop.get();
            client_worker_loops_.push_back(std::move(loop));
            client_worker_threads_.emplace_back([loop_ptr]() {
                loop_ptr->run();
            });
        }
    }

    ProxyServer::~ProxyServer() {
        gracefulShutdown();
    }

    void ProxyServer::run() {
        Logger::instance().notice("Caching HTTP proxy listening on port " + std::to_string(config_.port) +
                   " (client_threads=" + std::to_string(config_.max_client_threads) +
                   ", cache_init=" + std::to_string(config_.cache_initial_size) +
                   ", cache_max=" + std::to_string(config_.cache_max_size) +
                   ", ttl=" + std::to_string(config_.cache_ttl_seconds) + "s)",
                   listener_socket_.fd());

        acceptor_event_loop_.addFd(listener_socket_.fd(), POLLIN, [this](short returned_events) {
            if (returned_events & POLLIN) {
                handleAccept();
            }
        });

        acceptor_event_loop_.addFd(signal_handler_.fd(), POLLIN, [this](short returned_events) {
            if (returned_events & POLLIN) {
                int sig = signal_handler_.readSignal();
                if (sig == SIGINT || sig == SIGTERM) {
                    Logger::instance().notice(
                        std::string("Received shutdown signal (") +
                        (sig == SIGINT ? "SIGINT" : "SIGTERM") + ")");
                    acceptor_event_loop_.stop();
                }
            }
        });

        acceptor_event_loop_.run();
        gracefulShutdown();
    }

    void ProxyServer::rejectWith503(net::Socket client_sock, const std::string& client_addr) {
        Logger::instance().warn(
            "Active session limit reached (" + std::to_string(config_.max_active_sessions) +
            "), rejecting client " + client_addr + " with 503 Service Unavailable",
            client_sock.fd()
        );

        const std::string response = http::HttpBuilder::serviceUnavailable(
            "Maximum concurrent session limit reached. Please retry later.");
        const ssize_t sent = ::send(client_sock.fd(), response.data(), response.size(), MSG_NOSIGNAL);
        (void) sent;
        client_sock.close();
    }

    void ProxyServer::registerSession(size_t worker_idx, const std::shared_ptr<net::ClientSession>& session) {
        std::lock_guard lock(sessions_mutex_);
        worker_sessions_[worker_idx].insert(session);
    }

    void ProxyServer::unregisterSession(size_t worker_idx, const std::shared_ptr<net::ClientSession>& session) {
        bool all_drained = false;
        {
            std::lock_guard lock(sessions_mutex_);
            if (session) {
                worker_sessions_[worker_idx].erase(session);
            }
            if (active_sessions_count_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                all_drained = true;
            }
        }
        if (all_drained) {
            sessions_drained_cv_.notify_all();
        }
    }

    void ProxyServer::registerUpstream(const std::shared_ptr<net::UpstreamSession>& upstream) {
        std::lock_guard lock(upstream_sessions_mutex_);
        std::erase_if(active_upstreams_,
                      [](const auto& weak_up) { return weak_up.expired(); });
        active_upstreams_.push_back(upstream);
    }

    void ProxyServer::handleAccept() {
        while (!shutting_down_.load(std::memory_order_acquire)) {
            std::string client_addr;
            std::optional<net::Socket> client_socket_opt;
            try {
                client_socket_opt = listener_socket_.acceptClient(&client_addr);
            } catch (const std::exception& ex) {
                Logger::instance().error(std::string("acceptClient failed: ") + ex.what(), listener_socket_.fd());
                break;
            }

            if (!client_socket_opt.has_value()) {
                break;
            }

            net::Socket client_sock = std::move(*client_socket_opt);

            if (active_sessions_count_.load(std::memory_order_acquire) >= config_.max_active_sessions) {
                rejectWith503(std::move(client_sock), client_addr);
                continue;
            }

            const size_t worker_idx = next_worker_.fetch_add(1, std::memory_order_relaxed) % client_worker_loops_.size();
            net::EventLoop& target_loop = *client_worker_loops_[worker_idx];

            active_sessions_count_.fetch_add(1, std::memory_order_acq_rel);

            auto shared_sock = std::make_shared<net::Socket>(std::move(client_sock));
            target_loop.post([this, worker_idx, &target_loop, shared_sock, addr = std::move(client_addr)]() mutable {
                if (shutting_down_.load(std::memory_order_acquire)) {
                    shared_sock->close();
                    unregisterSession(worker_idx, nullptr);
                    return;
                }

                auto weak_holder = std::make_shared<std::weak_ptr<net::ClientSession> >();
                const auto session = std::make_shared<net::ClientSession>(
                    target_loop,
                    upstream_loop_,
                    dns_resolver_,
                    cache_manager_,
                    std::move(*shared_sock),
                    std::move(addr),
                    [this, worker_idx, weak_holder]() {
                        unregisterSession(worker_idx, weak_holder->lock());
                    },
                    [this](const std::shared_ptr<net::UpstreamSession>& upstream) {
                        registerUpstream(upstream);
                    });
                *weak_holder = session;

                registerSession(worker_idx, session);
                session->start();
            });
        }
    }

    void ProxyServer::gracefulShutdown() {
        bool expected = false;
        if (!shutting_down_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
            return;
        }

        auto& log = Logger::instance();

        // 1. Stop accepting new connections
        if (listener_socket_.valid()) {
            acceptor_event_loop_.removeFd(listener_socket_.fd());
            listener_socket_.close();
        }
        acceptor_event_loop_.removeFd(signal_handler_.fd());

        // 2. Force-close all active client sessions
        for (size_t i = 0; i < client_worker_loops_.size(); ++i) {
            client_worker_loops_[i]->post([this, i]() {
                std::vector<std::shared_ptr<net::ClientSession> > snapshot;
                {
                    std::lock_guard<std::mutex> lock(sessions_mutex_);
                    snapshot.assign(worker_sessions_[i].begin(), worker_sessions_[i].end());
                }
                for (auto& sess: snapshot) {
                    sess->forceClose();
                }
            });
        }

        {
            std::unique_lock<std::mutex> lock(sessions_mutex_);
            sessions_drained_cv_.wait(lock, [this]() {
                return active_sessions_count_.load(std::memory_order_acquire) == 0;
            });
        }
        log.notice("All connections closed");

        // 3. Stop GC worker and DNS resolver before tearing down event loops
        cache_gc_worker_.stop();
        dns_resolver_.stop();

        // 4. Cancel any background upstream fetches and stop upstream loop
        upstream_loop_.post([this]() {
            std::lock_guard<std::mutex> lock(upstream_sessions_mutex_);
            for (auto& weak_up: active_upstreams_) {
                if (auto up = weak_up.lock()) {
                    up->cancel();
                }
            }
            active_upstreams_.clear();
        });

        upstream_loop_.stop();
        if (upstream_thread_.joinable()) {
            upstream_thread_.join();
        }

        // 5. Stop and join all client worker loops
        for (auto& loop: client_worker_loops_) {
            loop->stop();
        }
        for (auto& t: client_worker_threads_) {
            if (t.joinable()) {
                t.join();
            }
        }
        log.notice("All threads have finished");
        log.notice("Proxy finished");
    }
}
