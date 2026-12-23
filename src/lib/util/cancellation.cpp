#include "util/cancellation.hpp"
#include <atomic>
#include <boost/asio/io_context.hpp>
#include <boost/asio/signal_set.hpp>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <utility>

namespace {

constexpr const char *NOTICE =
    "Cancelled: waiting for running work to stop, press Ctrl-C again to exit "
    "at once\n";

struct CancelState {
    std::mutex mutex;
    std::atomic<bool> requested = false;
    std::list<std::function<void(CancelLevel)>> listeners;
};

CancelState &cancel_state() {
    static CancelState state;
    return state;
}

bool is_ignored(int signal) {
#if defined(_WIN32) || defined(_WIN64)
    (void)signal;
    return false;
#else
    struct sigaction action{};
    return sigaction(signal, nullptr, &action) == 0 &&
           action.sa_handler == SIG_IGN;
#endif
}

class ClosedPipeGuard {
  public:
    ClosedPipeGuard() = default;
    ClosedPipeGuard(const ClosedPipeGuard &) = delete;
    ClosedPipeGuard &operator=(const ClosedPipeGuard &) = delete;

#ifdef SIGPIPE
    ~ClosedPipeGuard() {
        (void)std::signal(SIGPIPE, previous_);
    }

  private:
    void (*previous_)(int) = std::signal(SIGPIPE, SIG_IGN);
#endif
};

} // namespace

class SignalWatcher {
  public:
    SignalWatcher() {
        for (const int signal : {
                 SIGINT,
                 SIGTERM,
#ifdef SIGHUP
                 SIGHUP,
#endif
             }) {
            if (!is_ignored(signal)) {
                signals_.add(signal);
            }
        }
        wait();
        thread_ = std::thread([this] { context_.run(); });
    }

    ~SignalWatcher() {
        context_.stop();
        thread_.join();
    }

    SignalWatcher(const SignalWatcher &) = delete;
    SignalWatcher &operator=(const SignalWatcher &) = delete;

  private:
    void wait() {
        signals_.async_wait(
            [this](const boost::system::error_code &error, int) {
                if (!error) {
                    request_cancel();
                    wait();
                }
            });
    }

    ClosedPipeGuard closed_pipe_guard_;
    boost::asio::io_context context_;
    boost::asio::signal_set signals_{context_};
    std::thread thread_;
};

Cancelled::Cancelled() : std::runtime_error("Cancelled") {}

bool cancel_requested() {
    return cancel_state().requested.load();
}

void throw_if_cancelled() {
    if (cancel_requested()) {
        throw Cancelled();
    }
}

void request_cancel() {
    CancelState &state = cancel_state();
    const std::scoped_lock lock(state.mutex);
    const CancelLevel level = state.requested.exchange(true)
                                  ? CancelLevel::FORCED
                                  : CancelLevel::GRACEFUL;
    for (const auto &on_cancel : state.listeners) {
        on_cancel(level);
    }
    if (level == CancelLevel::FORCED || state.listeners.empty()) {
        std::_Exit(CANCELLED_EXIT_CODE);
    }
}

void announce_cancel() {
    std::cerr << NOTICE;
}

CancelListener::CancelListener(std::function<void(CancelLevel)> on_cancel) {
    CancelState &state = cancel_state();
    const std::scoped_lock lock(state.mutex);
    position_ =
        state.listeners.insert(state.listeners.end(), std::move(on_cancel));
}

CancelListener::~CancelListener() {
    CancelState &state = cancel_state();
    const std::scoped_lock lock(state.mutex);
    state.listeners.erase(position_);
}

CancelNotice::CancelNotice()
    : listener_([this](CancelLevel level) {
          if (level == CancelLevel::GRACEFUL) {
              printed_ = std::async(std::launch::async, announce_cancel);
          }
      }) {}

CancelScope::CancelScope() : watcher_(std::make_unique<SignalWatcher>()) {}

CancelScope::~CancelScope() {
    watcher_.reset();
    cancel_state().requested = false;
}
