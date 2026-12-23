#ifndef SRC_LIB_COMMAND_SYNC_PLAN_HPP_
#define SRC_LIB_COMMAND_SYNC_PLAN_HPP_

#include "core/tree.hpp"
#include "persistence/duplicates.hpp"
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
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::string error = {};
};

struct FoundRepo {
    std::string label;
    std::string path;
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::vector<std::string> inside = {};
};

struct SyncObservation {
    std::vector<Tree> trees;
    std::map<std::string, std::string> resolved_paths;
    std::map<std::string, RepoState> repos_on_disk;
    std::vector<HeldPath> held;
    std::vector<FoundRepo> found;
    RepoErrors duplicates;
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::map<std::string, std::string> missing_out_of_scope = {};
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

using Holders = std::map<std::string, std::string>;

struct SyncPlan {
    std::vector<RepoPlan> repos;
    std::vector<FoundRepo> pruned;
    std::vector<std::string> kept;
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::vector<std::string> prune_errors = {};
    Holders holders;
};

std::string
kept_message(const std::string &repo_label, const std::string &holder_label);

std::string skipped_message(const std::string &parent);

SyncPlan
plan_sync(const SyncObservation &observation, const SyncOptions &options);

bool has_errors(const SyncPlan &plan);

std::string render_sync_plan(const SyncPlan &plan, bool quiet = false);

#endif // SRC_LIB_COMMAND_SYNC_PLAN_HPP_
