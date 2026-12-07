#include "Socket.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace proxy::net {

Socket::Socket(int fd) noexcept : fd_(fd) {}

Socket::~Socket() {
    close();
}

Socket::Socket(Socket&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}

Socket& Socket::operator=(Socket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = std::exchange(other.fd_, -1);
    }
    return *this;
}

void Socket::close() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void Socket::setNonBlocking() {
    int flags = ::fcntl(fd_, F_GETFL, 0); //file control. Изменить свойства файла
    if (flags < 0) {
        throw std::system_error(errno, std::generic_category(), "fcntl(F_GETFL)");
    }
    if (::fcntl(fd_, F_SETFL, flags | O_NONBLOCK) < 0) {
        throw std::system_error(errno, std::generic_category(), "fcntl(F_SETFL, O_NONBLOCK)");
    }
}

Socket Socket::createNonBlockingTcp(int domain) {
    int fd = ::socket(domain, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category(), "socket");
    }
    return Socket(fd);
}

Socket Socket::createTcpListener(uint16_t port, int backlog) {
    Socket sock = createNonBlockingTcp(AF_INET);

    int opt = 1;
    if (const int code = ::setsockopt(sock.fd(), SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        throw std::system_error(code, std::generic_category(), "setsockopt(SO_REUSEADDR)");
    }

    sockaddr_in addr{ };
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (const int code = ::bind(sock.fd(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        throw std::system_error(code, std::generic_category(), "bind");
    }

    if (const int code = ::listen(sock.fd(), backlog) < 0) {
        throw std::system_error(code, std::generic_category(), "listen");
    }

    return sock;
}

std::optional<Socket> Socket::acceptClient(std::string* client_addr) const {
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);

    int client_fd = ::accept4(fd_, reinterpret_cast<sockaddr*>(&ss), &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (client_fd < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return std::nullopt;
        }
        throw std::system_error(errno, std::generic_category(), "accept4");
    }

    if (client_addr != nullptr) {
        char ip_buf[INET6_ADDRSTRLEN] = {};
        uint16_t remote_port = 0;
        if (ss.ss_family == AF_INET) {
            const auto* sin = reinterpret_cast<const sockaddr_in*>(&ss);
            ::inet_ntop(AF_INET, &sin->sin_addr, ip_buf, sizeof(ip_buf));
            remote_port = ntohs(sin->sin_port);
        } else if (ss.ss_family == AF_INET6) {
            const auto* sin6 = reinterpret_cast<const sockaddr_in6*>(&ss);
            ::inet_ntop(AF_INET6, &sin6->sin6_addr, ip_buf, sizeof(ip_buf));
            remote_port = ntohs(sin6->sin6_port);
        }
        *client_addr = std::string(ip_buf) + ":" + std::to_string(remote_port);
    }

    return Socket(client_fd);
}

int Socket::getPendingError() const {
    int err = 0;
    socklen_t len = sizeof(err);
    if (::getsockopt(fd_, SOL_SOCKET, SO_ERROR, &err, &len) < 0) {
        return errno;
    }
    return err;
}

}