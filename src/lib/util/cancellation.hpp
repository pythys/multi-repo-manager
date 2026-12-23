#ifndef SRC_LIB_UTIL_CANCELLATION_HPP_
#define SRC_LIB_UTIL_CANCELLATION_HPP_

#include <cstdint>
#include <functional>
#include <future>
#include <list>
#include <memory>
#include <stdexcept>

inline constexpr int CANCELLED_EXIT_CODE = 130;

class Cancelled : public std::runtime_error {
  public:
    Cancelled();
};

enum class CancelLevel : std::uint8_t { GRACEFUL, FORCED };

bool cancel_requested();

void throw_if_cancelled();

void request_cancel();

void announce_cancel();

class CancelListener {
  public:
    explicit CancelListener(std::function<void(CancelLevel)> on_cancel);
    ~CancelListener();

    CancelListener(const CancelListener &) = delete;
    CancelListener &operator=(const CancelListener &) = delete;

  private:
    std::list<std::function<void(CancelLevel)>>::iterator position_;
};

class CancelNotice {
  public:
    CancelNotice();

  private:
    std::future<void> printed_;
    CancelListener listener_;
};

class SignalWatcher;

class CancelScope {
  public:
    CancelScope();
    ~CancelScope();

    CancelScope(const CancelScope &) = delete;
    CancelScope &operator=(const CancelScope &) = delete;

  private:
    std::unique_ptr<SignalWatcher> watcher_;
};

#endif // SRC_LIB_UTIL_CANCELLATION_HPP_
