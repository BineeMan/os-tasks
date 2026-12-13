#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <poll.h>
#include <queue>
#include <unordered_map>
#include <vector>

namespace proxy::net {

    class EventLoop {
    public:
        using EventCallback = std::function<void(short revents)>; // returned events
        using Task = std::function<void()>;
        using Clock = std::chrono::steady_clock;

        EventLoop();
        ~EventLoop();

        EventLoop(const EventLoop&) = delete;
        EventLoop& operator=(const EventLoop&) = delete;

        // Must be called from the loop's owner thread.
        void addFd(int fd, short events, EventCallback cb);
        void updateFd(int fd, short events);
        void removeFd(int fd);

        // Thread-safe: schedules a callback to execute on the loop thread and wakes up poll().
        void post(Task task);
        void wakeup();

        // Schedules a one-shot timer on the loop thread.
        void runAfter(std::chrono::milliseconds delay, Task cb);

        void run();
        void stop();

    private:
        struct FdHandler {
            short events = 0;
            EventCallback callback;
            bool removed = false;
        };

        struct TimerItem {
            Clock::time_point deadline;
            uint64_t id;
            Task callback;

            bool operator>(const TimerItem& other) const noexcept {
                return deadline > other.deadline;
            }
        };

        void handleWakeup();
        void completePendingTasks();
        void processTimers();
        int computePollTimeoutMs() const;
        void cleanupRemovedFds();

        int wakeup_fd_ = -1;
        std::atomic<bool> running_{false};

        std::unordered_map<int, FdHandler> handlers_;
        bool has_removed_fds_ = false;

        mutable std::mutex task_mutex_;
        std::vector<Task> pending_tasks_;

        uint64_t next_timer_id_ = 1;
        std::priority_queue<TimerItem, std::vector<TimerItem>, std::greater<TimerItem>> timers_;
    };

}