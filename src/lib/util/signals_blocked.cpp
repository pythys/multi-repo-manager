#include "util/signals_blocked.hpp"

#if defined(_WIN32) || defined(_WIN64)
SignalsBlocked::SignalsBlocked() = default;

SignalsBlocked::~SignalsBlocked() = default;
#else
#include <array>
#include <unistd.h>

namespace {
constexpr std::array STOP_SIGNALS{SIGINT, SIGTERM, SIGHUP};
} // namespace

SignalsBlocked::SignalsBlocked() {
    sigset_t blocked;
    sigemptyset(&blocked);
    for (const int signal : STOP_SIGNALS) {
        sigaddset(&blocked, signal);
    }
    pthread_sigmask(SIG_BLOCK, &blocked, &previous_);
}

SignalsBlocked::~SignalsBlocked() {
    pthread_sigmask(SIG_SETMASK, &previous_, nullptr);
}

void SignalsBlocked::restore_defaults_in_child() const {
    setsid();
    struct sigaction action{};
    for (const int signal : STOP_SIGNALS) {
        if (sigaction(signal, nullptr, &action) == 0 &&
            action.sa_handler != SIG_IGN) {
            (void)std::signal(signal, SIG_DFL);
        }
    }
    (void)std::signal(SIGPIPE, SIG_DFL);
    pthread_sigmask(SIG_SETMASK, &previous_, nullptr);
}
#endif
