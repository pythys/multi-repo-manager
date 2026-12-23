#ifndef SRC_LIB_COMMAND_SYNC_HPP_
#define SRC_LIB_COMMAND_SYNC_HPP_

#include "command/sync_plan.hpp"
#include "util/command_options.hpp"

bool prune_repos(const SyncPlan &plan);

int run_sync(const SyncOptions &options);

#endif // SRC_LIB_COMMAND_SYNC_HPP_
