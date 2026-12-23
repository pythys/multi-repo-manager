#include "command/process_group.hpp"

#if defined(_WIN32) || defined(_WIN64)
#include <system_error>

void ProcessGroup::stop() const {
    kill();
}

void ProcessGroup::kill() const {
    std::error_code ec;
    group_.terminate(ec);
}

bool ProcessGroup::running() const {
    return false;
}
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

void ProcessGroup::stop() const {
    killpg(id_, SIGTERM);
}

void ProcessGroup::kill() const {
    killpg(id_, SIGKILL);
}

bool ProcessGroup::running() const {
    while (waitpid(-id_, nullptr, WNOHANG) > 0) {
    }
    return killpg(id_, 0) == 0;
}
#endif
