#include "EventLoop.hpp"

#include <algorithm>
#include <cerrno>
#include <sys/eventfd.h>
#include <system_error>
#include <unistd.h>

namespace proxy::net {
    EventLoop::EventLoop() {
        wakeup_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        // EFD_NONBLOCK - неблокирующий, EFD_CLOEXEC = close-on-exec
        if (wakeup_fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), "eventfd");
        }

        handlers_.emplace(wakeup_fd_, FdHandler{
                              .events = POLLIN,
                              .callback = [this](short) { handleWakeup(); },
                              .removed = false
                          });
    }

    EventLoop::~EventLoop() {
        if (wakeup_fd_ >= 0) {
            ::close(wakeup_fd_);
            wakeup_fd_ = -1;
        }
    }

    void EventLoop::addFd(int fd, short events, EventCallback cb) {
        auto fd_handler = handlers_.find(fd);
        if (fd_handler != handlers_.end()) {
            fd_handler->second.events = events;
            fd_handler->second.callback = std::move(cb);
            fd_handler->second.removed = false;
            return;
        }
        handlers_.emplace(fd, FdHandler{.events = events, .callback = std::move(cb), .removed = false});
    }

    void EventLoop::updateFd(int fd, short events) {
        auto it = handlers_.find(fd);
        if (it != handlers_.end() && !it->second.removed) {
            it->second.events = events;
        }
    }

    void EventLoop::removeFd(int fd) {
        auto it = handlers_.find(fd);
        if (it != handlers_.end()) {
            it->second.removed = true;
            it->second.callback = nullptr;
            has_removed_fds_ = true;
        }
    }

    void EventLoop::post(Task task) {
        {
            std::lock_guard<std::mutex> lock(task_mutex_);
            pending_tasks_.push_back(std::move(task));
        }
        wakeup();
    }

    void EventLoop::wakeup() {
        uint64_t one = 1;
        ssize_t n = ::write(wakeup_fd_, &one, sizeof(one));
        if (n < 0 && errno != EAGAIN && errno != EINTR) {
            //EAGAIN - близок к UINT64_MAX, EINTR- вызов прерван сигналом
            // Ignore only if wakeup_fd is already saturated; otherwise report error.
            throw std::system_error(errno, std::generic_category(), "write(eventfd)");
        }
    }

    void EventLoop::handleWakeup() {
        uint64_t val = 0;
        while (true) {
            ssize_t n = ::read(wakeup_fd_, &val, sizeof(val));
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break; // счётчик пуст - все прочитали
                }
                if (errno == EINTR) {
                    continue; // прервано сигналом - повторяем
                }
                throw std::system_error(errno, std::generic_category(), "read(eventfd)");
            }
            if (n == 0) {
                break;
            }
        }
    }

    void EventLoop::runAfter(std::chrono::milliseconds delay, Task cb) {
        timers_.push(TimerItem{
            .deadline = Clock::now() + delay,
            .id = next_timer_id_++,
            .callback = std::move(cb)
        });
    }

    int EventLoop::computePollTimeoutMs() const {
        if (!running_.load(std::memory_order_acquire)) {
            return 0;
        }
        {
            std::lock_guard<std::mutex> lock(task_mutex_);
            if (!pending_tasks_.empty()) {
                return 0;
            }
        }
        if (timers_.empty()) {
            return -1; // -1 - спать неопределенное время
        }

        const auto now = Clock::now();
        const auto next_deadline = timers_.top().deadline;
        if (next_deadline <= now) {
            return 0;
        }

        const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(next_deadline - now).count();
        return static_cast<int>(std::min<int64_t>(diff + 1, 60000));
    }

    void EventLoop::completePendingTasks() {
        std::vector<Task> tasks;
        {
            std::lock_guard<std::mutex> lock(task_mutex_);
            tasks.swap(pending_tasks_);
        }
        for (auto& task: tasks) {
            if (task) {
                task();
            }
        }
    }

    void EventLoop::processTimers() {
        const auto now = Clock::now();
        while (!timers_.empty() && timers_.top().deadline <= now) {
            Task cb = std::move(const_cast<TimerItem &>(timers_.top()).callback);
            timers_.pop();
            if (cb) {
                cb();
            }
        }
    }

    void EventLoop::cleanupRemovedFds() {
        if (!has_removed_fds_) {
            return;
        }
        for (auto it = handlers_.begin(); it != handlers_.end();) {
            if (it->second.removed) {
                it = handlers_.erase(it);
            } else {
                ++it;
            }
        }
        has_removed_fds_ = false;
    }

    void EventLoop::run() {
        running_.store(true, std::memory_order_release);
        std::vector<pollfd> poll_fds;

        while (running_.load(std::memory_order_acquire)) {
            cleanupRemovedFds();

            poll_fds.clear();
            poll_fds.reserve(handlers_.size());
            for (const auto& [fd, handler]: handlers_) {
                if (!handler.removed) {
                    poll_fds.push_back(pollfd{.fd = fd, .events = handler.events, .revents = 0});
                }
            }

            const int timeout_ms = computePollTimeoutMs();
            const int ready = ::poll(poll_fds.data(), static_cast<nfds_t>(poll_fds.size()), timeout_ms);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw std::system_error(errno, std::generic_category(), "poll");
            }

            if (ready > 0) {
                for (const auto& pfd: poll_fds) {
                    if (pfd.revents == 0) {
                        continue;
                    }
                    auto it = handlers_.find(pfd.fd);
                    if (it != handlers_.end() && !it->second.removed && it->second.callback) {
                        it->second.callback(pfd.revents);
                    }
                }
            }

            completePendingTasks(); // Срочные задачи
            processTimers();
        }

        completePendingTasks();
        cleanupRemovedFds();
    }

    void EventLoop::stop() {
        bool expected = true;
        if (running_.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
            wakeup();
        }
    }
}
