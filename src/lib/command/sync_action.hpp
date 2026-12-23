#ifndef SRC_LIB_COMMAND_SYNC_ACTION_HPP_
#define SRC_LIB_COMMAND_SYNC_ACTION_HPP_

#include "command/sync_plan.hpp"
#include <string>

void apply_action(
    const std::string &path,
    const SyncAction &action,
    bool new_clone);

#endif // SRC_LIB_COMMAND_SYNC_ACTION_HPP_
