#pragma once

namespace proxy::core {

    class SignalHandler {
    public:
        // Must be called in main() BEFORE spawning any worker threads.
        static void blockTerminationSignals();

        SignalHandler();
        ~SignalHandler();

        SignalHandler(const SignalHandler&) = delete;
        SignalHandler& operator=(const SignalHandler&) = delete;

        int fd() const noexcept { return sfd_; }

        // Drains pending signal info; returns signal number (SIGINT/SIGTERM) or -1 if EAGAIN.
        int readSignal();

    private:
        int sfd_ = -1;
    };

} // namespace proxy::core