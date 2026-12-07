#include "Config.hpp"

#include <algorithm>
#include <cctype>
#include <getopt.h>
#include <iostream>
#include <stdexcept>

namespace proxy::core {
    void Config::printHelp(const char* program_name) {
        std::cout << "Usage: " << program_name << " [OPTIONS]\n\n"
                << "Multithreaded caching HTTP/1.0 proxy server.\n\n"
                << "Options:\n"
                << "  -p, --port <port>                 Listening port (default: 8080)\n"
                << "  -t, --max-client-threads <num>    Worker thread pool size (default: 4)\n"
                << "      --cache-initial-size <size>   Initial cache size in bytes or K/M/G (default: 1M)\n"
                << "      --cache-max-size <size>       Maximum cache size in bytes or K/M/G (default: 10M)\n"
                << "      --cache-ttl <seconds>         Cache entry TTL in seconds (default: 5)\n"
                << "  -h, --help                        Show this help message and exit\n";
    }

    size_t Config::parseSizeWithSuffix(const std::string& raw) {
        if (raw.empty()) {
            throw std::invalid_argument("Empty size value");
        }

        std::string str = raw;
        // Allow optional trailing 'B' or 'b' (e.g., "10MB" -> "10M")
        if (str.size() > 1 && (str.back() == 'B' || str.back() == 'b')) {
            char prev = str[str.size() - 2];
            if (std::isalpha(static_cast<unsigned char>(prev))) {
                str.pop_back();
            }
        }

        size_t multiplier = 1;
        char suffix = str.back();
        if (std::isalpha(static_cast<unsigned char>(suffix))) {
            switch (std::toupper(static_cast<unsigned char>(suffix))) {
                case 'K':
                    multiplier = 1024ULL;
                    break;
                case 'M':
                    multiplier = 1024ULL * 1024ULL;
                    break;
                case 'G':
                    multiplier = 1024ULL * 1024ULL * 1024ULL;
                    break;
                default:
                    throw std::invalid_argument("Invalid size suffix in: " + raw);
            }
            str.pop_back();
        }

        if (str.empty() || !std::all_of(str.begin(), str.end(), [](unsigned char c) { return std::isdigit(c); })) {
            throw std::invalid_argument("Invalid numeric size value: " + raw);
        }

        size_t base = std::stoull(str);
        if (base == 0) {
            throw std::invalid_argument("Size must be greater than zero: " + raw);
        }

        return base * multiplier;
    }

    std::optional<Config> Config::parseArgs(int argc, char* argv[]) {
        Config cfg;

        enum LongOptId {
            OPT_CACHE_INIT = 1000,
            OPT_CACHE_MAX,
            OPT_CACHE_TTL
        };

        const option long_opts[] = {
            {"port", required_argument, nullptr, 'p'},
            {"max-client-threads", required_argument, nullptr, 't'},
            {"cache-initial-size", required_argument, nullptr, OPT_CACHE_INIT},
            {"cache-max-size", required_argument, nullptr, OPT_CACHE_MAX},
            {"cache-ttl", required_argument, nullptr, OPT_CACHE_TTL},
            {"help", no_argument, nullptr, 'h'},
            {nullptr, 0, nullptr, 0}
        };

        optind = 1;
        int opt = 0;
        while ((opt = getopt_long(argc, argv, "p:t:h", long_opts, nullptr)) != -1) {
            switch (opt) {
                case 'p': {
                    int p = std::stoi(optarg);
                    if (p <= 0 || p > 65535) {
                        throw std::invalid_argument("Port must be in range 1..65535");
                    }
                    cfg.port = static_cast<uint16_t>(p);
                    break;
                }
                case 't': {
                    long threads = std::stol(optarg);
                    if (threads <= 0 || threads > 1024) {
                        throw std::invalid_argument("max-client-threads must be in range 1..1024");
                    }
                    cfg.max_client_threads = static_cast<size_t>(threads);
                    break;
                }
                case OPT_CACHE_INIT:
                    cfg.cache_initial_size = parseSizeWithSuffix(optarg);
                    break;
                case OPT_CACHE_MAX:
                    cfg.cache_max_size = parseSizeWithSuffix(optarg);
                    break;
                case OPT_CACHE_TTL: {
                    std::string val = optarg;
                    if (!val.empty() && (val.back() == 's' || val.back() == 'S')) {
                        val.pop_back();
                    }
                    long ttl = std::stol(val);
                    if (ttl <= 0) {
                        throw std::invalid_argument("cache-ttl must be positive");
                    }
                    cfg.cache_ttl_seconds = static_cast<uint32_t>(ttl);
                    break;
                }
                case 'h':
                    printHelp(argv[0]);
                    return std::nullopt;
                default:
                    throw std::invalid_argument("Unknown or malformed CLI option");
            }
        }

        if (optind < argc) {
            throw std::invalid_argument(std::string("Unexpected positional argument: ") + argv[optind]);
        }

        if (cfg.cache_initial_size > cfg.cache_max_size) {
            throw std::invalid_argument("cache-initial-size cannot exceed cache-max-size");
        }

        return cfg;
    }
}
