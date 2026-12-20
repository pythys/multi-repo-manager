#include "command/sync_plan.hpp"
#include "util/common.hpp"
#include <algorithm>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace {
template <typename T>
const T *find_named(const std::vector<T> &items, const std::string &name) {
    const auto found = std::ranges::find(items, name, &T::name);
    return found == items.end() ? nullptr : &*found;
}

void add_action(
    RepoPlan &plan,
    SyncStep step,
    const std::string &name,
    const std::string &target = "") {
    plan.actions.push_back(
        SyncAction{.step = step, .name = name, .target = target});
}

void plan_remotes(
    const std::vector<Remote> &desired,
    const std::vector<Remote> &current,
    bool prune,
    RepoPlan &plan) {
    for (const auto &remote : current) {
        if (prune && !find_named(desired, remote.name)) {
            add_action(plan, SyncStep::REMOVE_REMOTE, remote.name);
        }
    }
    for (const auto &remote : desired) {
        const Remote *existing = find_named(current, remote.name);
        if (!existing) {
            add_action(plan, SyncStep::ADD_REMOTE, remote.name, remote.url);
        } else if (existing->url != remote.url) {
            add_action(plan, SyncStep::SET_REMOTE_URL, remote.name, remote.url);
        }
    }
}

void plan_branches(
    const std::vector<Branch> &desired,
    const std::vector<Branch> &current,
    bool prune,
    RepoPlan &plan) {
    if (desired.empty()) {
        return;
    }
    for (const auto &branch : desired) {
        const Branch *existing = find_named(current, branch.name);
        if (!existing) {
            add_action(
                plan,
                SyncStep::CREATE_BRANCH,
                branch.name,
                branch.remote);
        } else if (existing->remote != branch.remote) {
            add_action(
                plan,
                SyncStep::SET_UPSTREAM,
                branch.name,
                branch.remote);
        }
    }

    const Branch *checked_out = find_current_branch(current);
    const Branch *target = find_current_branch(desired);
    if (target && (!checked_out || checked_out->name != target->name)) {
        add_action(plan, SyncStep::SWITCH_BRANCH, target->name);
        checked_out = target;
    }

    for (const auto &branch : current) {
        if (branch.remote.empty() || find_named(desired, branch.name)) {
            continue;
        }
        const std::string label = "branch `" + branch.name + "`: ";
        if (!prune) {
            plan.kept.push_back(label + "not in config");
        } else if (&branch == checked_out) {
            plan.kept.push_back(label + "checked out");
        } else {
            add_action(plan, SyncStep::REMOVE_BRANCH, branch.name);
        }
    }
}

std::vector<std::string> find_errors(
    const Repo &repo,
    const RepoState *state,
    const std::string &missing_parent,
    bool prune_remotes) {
    if (state && !state->error.empty()) {
        return {state->error};
    }
    if (!state && !missing_parent.empty()) {
        return {skipped_message(missing_parent)};
    }
    if (!state && !find_named(repo.remotes, "origin")) {
        return {"No remote `origin` to clone from"};
    }
    std::vector<std::string> errors;
    for (const auto &branch : repo.branches) {
        const std::string label = "Branch `" + branch.name + "` ";
        if (branch.remote.empty()) {
            errors.push_back(label + "has no remote");
            continue;
        }
        const Branch *existing =
            state ? find_named(state->branches, branch.name) : nullptr;
        const bool tracked = existing && existing->remote == branch.remote;
        const bool on_disk = state && find_named(state->remotes, branch.remote);
        const bool usable = on_disk ? !prune_remotes : tracked;
        if (!usable && !find_named(repo.remotes, branch.remote)) {
            errors.push_back(
                label + "needs remote `" + branch.remote +
                "`, which is not in config");
        }
    }
    return errors;
}

void plan_changes(
    const Repo &repo,
    const RepoState *state,
    const SyncOptions &options,
    RepoPlan &plan) {
    RepoState current;
    if (state) {
        current = *state;
    } else {
        const Remote &origin = *find_named(repo.remotes, "origin");
        add_action(plan, SyncStep::CLONE, repo.name, origin.url);
        current.remotes = {origin};
    }
    plan_remotes(repo.remotes, current.remotes, options.prune_remotes, plan);
    plan_branches(
        repo.branches,
        current.branches,
        options.prune_branches,
        plan);
}

struct InScopeRepo {
    const Repo *repo;
    const RepoState *state;
    std::string path;
};

void list_repos(
    const SyncObservation &observation,
    const Tree &tree,
    const std::vector<Repo> &repos,
    std::vector<InScopeRepo> &listed,
    SyncPlan &plan) {
    for (const auto &repo : repos) {
        const std::string path = construct_repo_path(tree.path, repo.name);
        const auto state = observation.repos_on_disk.find(path);
        const auto resolved = observation.resolved_paths.find(path);
        listed.push_back({
            .repo = &repo,
            .state = state == observation.repos_on_disk.end() ? nullptr
                                                              : &state->second,
            .path = resolved == observation.resolved_paths.end()
                        ? path
                        : resolved->second,
        });
        RepoPlan repo_plan;
        repo_plan.root = tree.root;
        repo_plan.name = repo.name;
        plan.repos.push_back(repo_plan);
        list_repos(observation, tree, repo.children, listed, plan);
    }
}

using RepoIndexes = std::map<std::string, std::size_t>;

std::optional<std::size_t>
find_parent(const RepoIndexes &indexes, std::filesystem::path path) {
    while (path.has_relative_path()) {
        path = path.parent_path();
        const auto parent = indexes.find(path.string());
        if (parent != indexes.end()) {
            return parent->second;
        }
    }
    return std::nullopt;
}

void plan_repos(
    const SyncObservation &observation,
    const SyncOptions &options,
    SyncPlan &plan) {
    std::vector<InScopeRepo> repos;
    for (const auto &tree : observation.trees) {
        list_repos(observation, tree, tree.repos, repos, plan);
    }
    RepoIndexes parents_first;
    for (std::size_t i = 0; i < repos.size(); ++i) {
        const auto [first, inserted] = parents_first.emplace(repos[i].path, i);
        if (!inserted) {
            const RepoPlan &declared = plan.repos[first->second];
            plan.repos[i].errors.push_back(
                "Already declared as `" +
                construct_repo_path(declared.root, declared.name) + "`");
        }
    }
    for (const auto &[path, index] : parents_first) {
        const auto &[repo, state, _] = repos[index];
        RepoPlan &repo_plan = plan.repos[index];
        repo_plan.parent = find_parent(parents_first, path);
        std::string missing_parent;
        if (repo_plan.parent && !repos[*repo_plan.parent].state &&
            !plan.repos[*repo_plan.parent].errors.empty()) {
            missing_parent = repos[*repo_plan.parent].repo->name;
        }
        repo_plan.errors =
            find_errors(*repo, state, missing_parent, options.prune_remotes);
        if (repo_plan.errors.empty()) {
            plan_changes(*repo, state, options, repo_plan);
        }
    }
}

void hold(
    const std::string &path,
    const std::string &label,
    std::map<std::string, std::string> &holders) {
    std::filesystem::path directory = path;
    while (holders.emplace(directory.string(), label).second) {
        directory = directory.parent_path();
    }
}

void plan_prune(const SyncObservation &observation, SyncPlan &plan) {
    std::set<std::string> handled;
    std::map<std::string, std::string> holders;
    for (const auto &held : observation.held) {
        handled.insert(held.path);
        hold(held.path, held.label, holders);
        for (const auto &path : held.depends_on) {
            hold(path, held.label, holders);
        }
    }
    for (const auto &repo : observation.found) {
        if (!handled.insert(repo.path).second) {
            continue;
        }
        const auto holder = holders.find(repo.path);
        if (holder == holders.end()) {
            plan.pruned.push_back(repo);
        } else {
            plan.kept.push_back(
                "repo `" + repo.label + "`: contains `" + holder->second + "`");
        }
    }
}

std::string describe(const SyncAction &action) {
    const std::string name = "`" + action.name + "`";
    const std::string upstream = "`" + action.target + "/" + action.name + "`";
    switch (action.step) {
    case SyncStep::CLONE:
        return "clone " + action.target;
    case SyncStep::REMOVE_REMOTE:
        return "remove remote " + name;
    case SyncStep::ADD_REMOTE:
        return "add remote " + name + " (" + action.target + ")";
    case SyncStep::SET_REMOTE_URL:
        return "change remote " + name + " to " + action.target;
    case SyncStep::CREATE_BRANCH:
        return "create branch " + name + " tracking " + upstream;
    case SyncStep::SET_UPSTREAM:
        return "change branch " + name + " to track " + upstream;
    case SyncStep::SWITCH_BRANCH:
        return "switch to branch " + name;
    case SyncStep::REMOVE_BRANCH:
        return "remove branch " + name;
    }
    throw std::logic_error("Unknown sync step");
}
} // namespace

std::string skipped_message(const std::string &parent) {
    return "Skipped: parent `" + parent + "` could not be cloned";
}

SyncPlan
plan_sync(const SyncObservation &observation, const SyncOptions &options) {
    SyncPlan plan;
    plan_repos(observation, options, plan);
    plan_prune(observation, plan);
    return plan;
}

bool has_errors(const SyncPlan &plan) {
    return std::ranges::any_of(plan.repos, [](const RepoPlan &repo) {
        return !repo.errors.empty();
    });
}

std::string render_sync_plan(const SyncPlan &plan, bool quiet) {
    std::string text;
    bool changes = false;
    for (const auto &repo : plan.repos) {
        if (repo.actions.empty() && repo.kept.empty() && repo.errors.empty()) {
            continue;
        }
        text += construct_repo_path(repo.root, repo.name) + "\n";
        for (const auto &error : repo.errors) {
            text += "  error: " + error + "\n";
        }
        for (const auto &action : repo.actions) {
            text += "  " + describe(action) + "\n";
            changes = true;
        }
        for (const auto &kept : repo.kept) {
            text += "  keep " + kept + "\n";
        }
    }
    for (const auto &repo : plan.pruned) {
        text += "delete repo `" + repo.label + "`\n";
        changes = true;
    }
    for (const auto &kept : plan.kept) {
        text += "keep " + kept + "\n";
    }
    if (!changes && !quiet) {
        text += "Nothing would change\n";
    }
    return text;
}
