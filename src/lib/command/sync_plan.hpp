#ifndef SRC_LIB_COMMAND_SYNC_PLAN_HPP_
#define SRC_LIB_COMMAND_SYNC_PLAN_HPP_

#include "core/tree.hpp"
#include "util/command_options.hpp"
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct RepoState {
    std::vector<Remote> remotes;
    std::vector<Branch> branches;
    std::string error;
};

struct HeldPath {
    std::string label;
    std::string path;
    std::vector<std::string> depends_on;
};

struct FoundRepo {
    std::string label;
    std::string path;
};

struct SyncObservation {
    std::vector<Tree> trees;
    std::map<std::string, std::string> resolved_paths;
    std::map<std::string, RepoState> repos_on_disk;
    std::vector<HeldPath> held;
    std::vector<FoundRepo> found;
};

enum class SyncStep : std::uint8_t {
    CLONE,
    REMOVE_REMOTE,
    ADD_REMOTE,
    SET_REMOTE_URL,
    CREATE_BRANCH,
    SET_UPSTREAM,
    SWITCH_BRANCH,
    REMOVE_BRANCH,
};

struct SyncAction {
    SyncStep step;
    std::string name;
    std::string target;
};

struct RepoPlan {
    std::string root;
    std::string name;
    std::optional<std::size_t> parent;
    std::vector<SyncAction> actions;
    std::vector<std::string> kept;
    std::vector<std::string> errors;
};

struct SyncPlan {
    std::vector<RepoPlan> repos;
    std::vector<FoundRepo> pruned;
    std::vector<std::string> kept;
};

std::string skipped_message(const std::string &parent);

SyncPlan
plan_sync(const SyncObservation &observation, const SyncOptions &options);

bool has_errors(const SyncPlan &plan);

std::string render_sync_plan(const SyncPlan &plan, bool quiet = false);

#endif // SRC_LIB_COMMAND_SYNC_PLAN_HPP_
