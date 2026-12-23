#ifndef SRC_LIB_UTIL_SIGNALS_BLOCKED_HPP_
#define SRC_LIB_UTIL_SIGNALS_BLOCKED_HPP_

#include <csignal>

class SignalsBlocked {
  public:
    SignalsBlocked();
    ~SignalsBlocked();

    SignalsBlocked(const SignalsBlocked &) = delete;
    SignalsBlocked &operator=(const SignalsBlocked &) = delete;

#if !defined(_WIN32) && !defined(_WIN64)
    void restore_defaults_in_child() const;

  private:
    sigset_t previous_{};
#endif
};

#endif // SRC_LIB_UTIL_SIGNALS_BLOCKED_HPP_
