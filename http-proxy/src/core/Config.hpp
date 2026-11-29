#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace proxy::core {

    struct Config {
        uint16_t port = 8080;
        size_t max_client_threads = 4;
        size_t cache_initial_size = 1024 * 1024;       // 1 MiB
        size_t cache_max_size = 10 * 1024 * 1024;      // 10 MiB
        uint32_t cache_ttl_seconds = 5;
        int listen_backlog = 128;
        size_t max_active_sessions = 1024;

        static std::optional<Config> parseArgs(int argc, char* argv[]);
        static void printHelp(const char* program_name);
        static size_t parseSizeWithSuffix(const std::string& value);
    };

} // namespace proxy::core