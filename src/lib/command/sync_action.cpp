#include "command/sync_action.hpp"
#include "core/tree.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void track_remote_branch(
    const std::string &path,
    const Branch &branch,
    bool new_clone) {
    const auto branches = GitManager::get_local_branches(path);
    const auto existing =
        std::ranges::find(branches, branch.name, &Branch::name);
    const bool exists = existing != branches.end();
    if (exists && existing->remote == branch.remote) {
        return;
    }
    const auto commit =
        GitManager::fetch_branch(path, branch.remote, branch.name);
    if (!commit) {
        throw std::runtime_error(
            "Missing remote branch " + branch.remote + "/" + branch.name);
    }
    if (exists) {
        if (new_clone && existing->is_current) {
            GitManager::reset_hard(path, *commit);
        }
        GitManager::set_branch_upstream(path, branch.name, branch.remote);
    } else {
        GitManager::add_branch(path, branch);
    }
}
} // namespace

void apply_action(
    const std::string &path,
    const SyncAction &action,
    bool new_clone) {
    const Remote remote{.name = action.name, .url = action.target};
    const Branch branch{
        .name = action.name,
        .remote = action.target,
        .is_current = false,
    };
    switch (action.step) {
    case SyncStep::CLONE:
        GitManager::clone(action.target, path);
        return;
    case SyncStep::REMOVE_REMOTE:
        GitManager::remove_remote(path, remote);
        return;
    case SyncStep::ADD_REMOTE:
        GitManager::add_remote(path, remote);
        return;
    case SyncStep::SET_REMOTE_URL:
        GitManager::set_remote_url(path, remote);
        return;
    case SyncStep::CREATE_BRANCH:
    case SyncStep::SET_UPSTREAM:
        track_remote_branch(path, branch, new_clone);
        return;
    case SyncStep::SWITCH_BRANCH:
        GitManager::switch_branch(path, branch.name);
        return;
    case SyncStep::REMOVE_BRANCH:
        GitManager::remove_branch(path, branch);
        return;
    }
}
