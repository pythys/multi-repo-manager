#ifndef SRC_LIB_COMMAND_STAGED_CLONE_HPP_
#define SRC_LIB_COMMAND_STAGED_CLONE_HPP_

#include "command/sync_plan.hpp"
#include <filesystem>
#include <string>
#include <vector>

inline constexpr const char *STAGING_PREFIX = ".mrm-clone-";

bool is_staging(const std::filesystem::path &path);

void clone_repository(
    const std::string &repo_path,
    const std::vector<SyncAction> &actions);

#endif // SRC_LIB_COMMAND_STAGED_CLONE_HPP_
