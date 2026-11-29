#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <string_view>

namespace proxy::core {

    enum class LogLevel {
        DEBUG = 0,
        LOG = 1,
        NOTICE = 2,
        WARN = 3,
        ERROR = 4
    };

    class Logger {
    public:
        static Logger& instance();

        void setMinLevel(LogLevel level);
        LogLevel minLevel() const noexcept;

        void log(LogLevel level,
                 std::string_view message,
                 int socket_fd = -1,
                 std::string_view url = "");

        void debug(std::string_view msg, int fd = -1, std::string_view url = "") {
            log(LogLevel::DEBUG, msg, fd, url);
        }
        void info(std::string_view msg, int fd = -1, std::string_view url = "") {
            log(LogLevel::LOG, msg, fd, url);
        }
        void notice(std::string_view msg, int fd = -1, std::string_view url = "") {
            log(LogLevel::NOTICE, msg, fd, url);
        }
        void warn(std::string_view msg, int fd = -1, std::string_view url = "") {
            log(LogLevel::WARN, msg, fd, url);
        }
        void error(std::string_view msg, int fd = -1, std::string_view url = "") {
            log(LogLevel::ERROR, msg, fd, url);
        }

    private:
        Logger() = default;
        static const char* levelToString(LogLevel level) noexcept;

        std::atomic<LogLevel> min_level_{LogLevel::DEBUG};
        mutable std::mutex mutex_;
    };

} // namespace proxy::core