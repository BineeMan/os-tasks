#pragma once

#include <cstdint>
#include <string>
#include <sys/socket.h>
#include <vector>

namespace proxy::net {
    struct ResolvedEndpoint {
        int family = AF_UNSPEC;
        int socktype = SOCK_STREAM; // потоковая передача данных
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
        DnsResolver() = delete;

        static DnsResult resolve(const std::string &host, uint16_t port);

    private:
        static void sortIpv4First(std::vector<ResolvedEndpoint> &endpoints);
    };
}
