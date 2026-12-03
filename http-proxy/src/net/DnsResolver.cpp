#include "net/DnsResolver.hpp"

#include <algorithm>
#include <cstring>
#include <netdb.h>

namespace proxy::net {

    void DnsResolver::sortIpv4First(std::vector<ResolvedEndpoint>& endpoints) {
        std::stable_sort(endpoints.begin(), endpoints.end(),
                         [](const ResolvedEndpoint& a, const ResolvedEndpoint& b) {
                             return (a.family == AF_INET) && (b.family != AF_INET);
                         });
    }

    DnsResult DnsResolver::resolve(const std::string& host, uint16_t port) {
        DnsResult result;

        addrinfo addr_info{};
        addr_info.ai_family = AF_UNSPEC;
        addr_info.ai_socktype = SOCK_STREAM;
        addr_info.ai_protocol = IPPROTO_TCP;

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