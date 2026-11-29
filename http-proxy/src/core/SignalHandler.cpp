#include "SignalHandler.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <sys/signalfd.h>
#include <system_error>
#include <unistd.h>

namespace proxy::core {

    namespace {
        sigset_t createTerminationMask() {
            sigset_t mask;
            sigemptyset(&mask);
            sigaddset(&mask, SIGINT);
            sigaddset(&mask, SIGTERM);
            return mask;
        }
    }

    void SignalHandler::blockTerminationSignals() {
        // Also ignore SIGPIPE so broken client/upstream sockets return EPIPE instead of killing the process.
        struct sigaction sa{};
        sa.sa_handler = SIG_IGN;
        sigemptyset(&sa.sa_mask);
        if (sigaction(SIGPIPE, &sa, nullptr) != 0) {
            throw std::system_error(errno, std::generic_category(), "sigaction(SIGPIPE)");
        }

        sigset_t mask = createTerminationMask();
        int rc = pthread_sigmask(SIG_BLOCK, &mask, nullptr);
        if (rc != 0) {
            throw std::system_error(rc, std::generic_category(), "pthread_sigmask");
        }
    }

    SignalHandler::SignalHandler() {
        sigset_t mask = createTerminationMask();
        sfd_ = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
        if (sfd_ < 0) {
            throw std::system_error(errno, std::generic_category(), "signalfd");
        }
    }

    SignalHandler::~SignalHandler() {
        if (sfd_ >= 0) {
            ::close(sfd_);
            sfd_ = -1;
        }
    }

    int SignalHandler::readSignal() {
        signalfd_siginfo info{};
        ssize_t n = ::read(sfd_, &info, sizeof(info));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return -1;
            }
            throw std::system_error(errno, std::generic_category(), "read(signalfd)");
        }
        if (n != sizeof(info)) {
            return -1;
        }
        return static_cast<int>(info.ssi_signo);
    }

} // namespace proxy::core