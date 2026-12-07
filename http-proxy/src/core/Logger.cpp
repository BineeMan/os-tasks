#include "Logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>

namespace proxy::core {
    Logger& Logger::instance() {
        static Logger inst;
        return inst;
    }

    void Logger::setMinLevel(LogLevel level) {
        min_level_.store(level, std::memory_order_relaxed);
    }

    LogLevel Logger::minLevel() const noexcept {
        return min_level_.load(std::memory_order_relaxed);
    }

    const char* Logger::levelToString(LogLevel level) noexcept {
        switch (level) {
            case LogLevel::DEBUG: return "DEBUG";
            case LogLevel::LOG: return "LOG";
            case LogLevel::NOTICE: return "NOTICE";
            case LogLevel::WARN: return "WARN";
            case LogLevel::ERROR: return "ERROR";
        }
        return "UNKNOWN";
    }

    void Logger::log(LogLevel level,
                     std::string_view message,
                     int socket_fd,
                     std::string_view url) {
        if (level < min_level_.load(std::memory_order_relaxed)) {
            return;
        }

        const auto now = std::chrono::system_clock::now();
        const auto time_t_now = std::chrono::system_clock::to_time_t(now);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            now.time_since_epoch()) % 1000;

        std::tm tm_buf{};
        localtime_r(&time_t_now, &tm_buf);

        std::ostringstream oss;
        oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S")
                << '.' << std::setfill('0') << std::setw(3) << ms.count()
                << " [" << levelToString(level) << "]"
                << " [tid:" << std::this_thread::get_id() << "]";

        if (socket_fd >= 0) {
            oss << " [fd:" << socket_fd << "]";
        }
        if (!url.empty()) {
            oss << " [url:" << url << "]";
        }
        oss << " " << message << '\n';

        const std::string line = oss.str();

        std::lock_guard<std::mutex> lock(mutex_);
        if (level >= LogLevel::WARN) {
            std::cerr << line;
            std::cerr.flush();
        } else {
            std::cout << line;
            std::cout.flush();
        }
    }
}
