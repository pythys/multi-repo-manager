#ifndef SRC_LIB_COMMAND_PROCESS_GROUP_HPP_
#define SRC_LIB_COMMAND_PROCESS_GROUP_HPP_

#include "util/signals_blocked.hpp"
#include <boost/process/v1.hpp>
#include <boost/process/v1/extend.hpp>
#include <utility>

#if !defined(_WIN32) && !defined(_WIN64)
#include <sys/types.h>
#endif

class ProcessGroup {
  public:
    template <typename... Properties>
    boost::process::v1::child spawn(Properties &&...properties) {
        namespace bp = boost::process::v1;
#if defined(_WIN32) || defined(_WIN64)
        return bp::child(std::forward<Properties>(properties)..., group_);
#else
        const SignalsBlocked signals;
        bp::child process(
            std::forward<Properties>(properties)...,
            bp::extend::on_exec_setup = [&](auto &) {
                signals.restore_defaults_in_child();
            });
        id_ = process.id();
        return process;
#endif
    }

    void stop() const;
    void kill() const;
    bool running() const;

  private:
#if defined(_WIN32) || defined(_WIN64)
    mutable boost::process::v1::group group_;
#else
    pid_t id_ = 0;
#endif
};

#endif // SRC_LIB_COMMAND_PROCESS_GROUP_HPP_
