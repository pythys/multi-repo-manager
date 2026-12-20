#ifndef SRC_LIB_VCS_GIT_MANAGER_HPP_
#define SRC_LIB_VCS_GIT_MANAGER_HPP_

#include "core/tree.hpp"
#include "util/constants.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class BranchSyncState : std::uint8_t {
    UP_TO_DATE,
    SOURCE_AHEAD,
    TARGET_AHEAD,
    DIVERGED,
};

enum class SwitchMode : std::uint8_t { PRESERVE, FORCE };

class GitManager {
  public:
    static bool is_repo(const std::string &path);

    static void init(const std::string &path, const std::string &branch);

    static void commit(const std::string &path, const std::string &message);

    static void
    create_branch(const std::string &path, const std::string &branch_name);

    static void clone(
        const std::string &source,
        const std::string &destination,
        int timeout = DEFAULT_TIMEOUT,
        int depth = 0,
        const std::string &ref = "");

    static void add_remote(const std::string &path, const Remote &remote);

    static void remove_remote(const std::string &path, const Remote &remote);

    static void set_remote_url(const std::string &path, const Remote &remote);

    static std::vector<std::string> get_history_paths(const std::string &path);

    static std::vector<Remote> get_remotes(const std::string &path);

    static void add_branch(const std::string &path, const Branch &branch);

    static void remove_branch(const std::string &path, const Branch &branch);

    static bool set_branch_upstream(
        const std::string &path,
        const std::string &branch_name,
        const std::string &remote_name,
        int timeout = DEFAULT_TIMEOUT);

    static std::vector<Branch> get_branches(const std::string &path);

    static std::vector<Branch> get_local_branches(const std::string &path);

    static void check_tracked_branches(const std::string &path);

    static bool
    branch_exists(const std::string &path, const std::string &branch_name);

    static void switch_branch(
        const std::string &path,
        const std::string &branch_name,
        SwitchMode mode = SwitchMode::PRESERVE);

    static void
    reset_hard(const std::string &path, const std::string &revision);

    static std::optional<std::string> fetch_branch(
        const std::string &path,
        const std::string &remote_name,
        const std::string &branch,
        int timeout = DEFAULT_TIMEOUT);

    static std::vector<std::string>
    fast_forward(const std::string &path, int timeout = DEFAULT_TIMEOUT);

    static void push(
        const std::string &path,
        const std::string &remote_name,
        const std::string &source,
        const std::string &remote_branch,
        int timeout = DEFAULT_TIMEOUT);

    static BranchSyncState compare_branches(
        const std::string &path,
        const std::string &source,
        const std::string &target);

    static BranchSyncState compare_branch_to_remote(
        const std::string &path,
        const std::string &source_branch,
        const std::string &target_remote,
        const std::string &target_branch,
        int timeout = DEFAULT_TIMEOUT);

    static RepoStatus get_status(const std::string &path);
};

#endif // SRC_LIB_VCS_GIT_MANAGER_HPP_
