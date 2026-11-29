#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace proxy::net {

    class Socket {
    public:
        Socket() noexcept = default;
        explicit Socket(int fd) noexcept;
        ~Socket();

        Socket(const Socket&) = delete;
        Socket& operator=(const Socket&) = delete;

        Socket(Socket&& other) noexcept;
        Socket& operator=(Socket&& other) noexcept;

        static Socket createTcpListener(uint16_t port, int backlog);
        static Socket createNonBlockingTcp(int domain);

        std::optional<Socket> acceptClient(std::string* client_addr = nullptr) const;
        void setNonBlocking();
        int getPendingError() const;

        int fd() const noexcept { return fd_; }
        bool valid() const noexcept { return fd_ >= 0; }
        void close() noexcept;

    private:
        int fd_ = -1;
    };

}