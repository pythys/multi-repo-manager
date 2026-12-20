#include "command/sync.hpp"
#include "command/repo_run.hpp"
#include "command/sync_plan.hpp"
#include "core/tree.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "util/common.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {
namespace fs = std::filesystem;

std::string resolve(const fs::path &path) {
    return normalize_path(fs::weakly_canonical(path).string());
}

void observe_repos(
    const Tree &tree,
    const std::vector<Repo> &repos,
    SyncObservation &observation) {
    for (const auto &repo : repos) {
        const std::string path = construct_repo_path(tree.path, repo.name);
        observation.resolved_paths[path] = resolve(path);
        if (GitManager::is_repo(path)) {
            RepoState &state = observation.repos_on_disk[path];
            try {
                state.remotes = GitManager::get_remotes(path);
                state.branches = GitManager::get_local_branches(path);
            } catch (const std::exception &e) {
                state.error = e.what();
            }
        }
        observe_repos(tree, repo.children, observation);
    }
}

HeldPath observe_held(const std::string &label, const fs::path &path) {
    HeldPath held{
        .label = label,
        .path = resolve(path),
        .depends_on = {},
    };
    for (fs::path parent = path.parent_path(); parent.has_relative_path();
         parent = parent.parent_path()) {
        held.depends_on.push_back(resolve(parent));
    }
    if (GitManager::is_repo(path.string())) {
        const auto history = GitManager::get_history_paths(path.string());
        held.depends_on.insert(
            held.depends_on.end(),
            history.begin(),
            history.end());
    }
    return held;
}

void observe_declared(
    const Tree &tree,
    const std::vector<Repo> &repos,
    SyncObservation &observation) {
    for (const auto &repo : repos) {
        observation.held.push_back(observe_held(
            construct_repo_path(tree.root, repo.name),
            construct_repo_path(tree.path, repo.name)));
        observe_declared(tree, repo.children, observation);
    }
}

SyncObservation observe(const SyncOptions &options) {
    const std::vector<Tree> all_trees = get_dependencies(options.config_file);
    SyncObservation observation;
    observation.trees = filter_trees_by_root(all_trees, options.root_patterns);
    for (const auto &tree : observation.trees) {
        observe_repos(tree, tree.repos, observation);
    }
    if (!options.prune_repos) {
        return observation;
    }
    for (const auto &tree : observation.trees) {
        if (!tree.has_repos) {
            throw std::runtime_error(
                "Tree `" + tree.root +
                "` has no `repos`; write `repos: []` to prune every repo in "
                "it");
        }
    }
    const fs::path config = fs::absolute(options.config_file);
    if (fs::is_regular_file(config)) {
        observation.held.push_back(observe_held(
            options.config_file,
            fs::canonical(config.parent_path()) / config.filename()));
    }
    for (const auto &tree : all_trees) {
        observe_declared(tree, tree.repos, observation);
    }
    for (const auto &tree : observation.trees) {
        for (const auto &repo : find_repos(tree.path)) {
            const fs::path path = construct_repo_path(tree.path, repo.name);
            observation.found.push_back(
                FoundRepo{
                    .label = construct_repo_path(tree.root, repo.name),
                    .path = resolve(path),
                });
        }
    }
    return observation;
}

void track_remote_branch(
    const std::string &path,
    const Branch &branch,
    bool new_clone,
    int timeout_seconds) {
    const auto branches = GitManager::get_local_branches(path);
    const auto existing =
        std::ranges::find(branches, branch.name, &Branch::name);
    const bool exists = existing != branches.end();
    if (exists && existing->remote == branch.remote) {
        return;
    }
    const auto commit = GitManager::fetch_branch(
        path,
        branch.remote,
        branch.name,
        timeout_seconds);
    if (!commit) {
        throw std::runtime_error(
            "Missing remote branch " + branch.remote + "/" + branch.name);
    }
    if (exists) {
        if (new_clone && existing->is_current) {
            GitManager::reset_hard(path, *commit);
        }
        GitManager::set_branch_upstream(
            path,
            branch.name,
            branch.remote,
            timeout_seconds);
    } else {
        GitManager::add_branch(path, branch);
    }
}

void apply_action(
    const std::string &path,
    const SyncAction &action,
    bool new_clone,
    int timeout_seconds) {
    const Remote remote{.name = action.name, .url = action.target};
    const Branch branch{
        .name = action.name,
        .remote = action.target,
        .is_current = false,
    };
    switch (action.step) {
    case SyncStep::CLONE:
        GitManager::clone(action.target, path, timeout_seconds);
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
        track_remote_branch(path, branch, new_clone, timeout_seconds);
        return;
    case SyncStep::SWITCH_BRANCH:
        GitManager::switch_branch(path, branch.name);
        return;
    case SyncStep::REMOVE_BRANCH:
        GitManager::remove_branch(path, branch);
        return;
    }
}

void sync_repository(RepoJob &job, const SyncPlan &plan, int timeout_seconds) {
    const bool on_disk = GitManager::is_repo(job.path());
    const RepoJob *parent = job.parent();
    if (!on_disk && parent != nullptr && parent->failed() &&
        !GitManager::is_repo(parent->path())) {
        job.fail(skipped_message(parent->repo().name));
        return;
    }
    const auto repo_plan =
        std::ranges::find_if(plan.repos, [&](const RepoPlan &candidate) {
            return candidate.root == job.tree().root &&
                   candidate.name == job.repo().name;
        });
    for (const auto &error : repo_plan->errors) {
        job.fail(error);
    }
    if (job.failed()) {
        return;
    }
    job.info(on_disk ? "Updating repository" : "Cloning repository");
    for (const auto &action : repo_plan->actions) {
        apply_action(job.path(), action, !on_disk, timeout_seconds);
    }
    for (const auto &kept : repo_plan->kept) {
        job.warn("Keeping " + kept);
    }
}

bool prune_repos(const SyncPlan &plan) {
    for (const auto &kept : plan.kept) {
        std::cerr << "Warning: keeping " << kept << '\n';
    }
    bool pruned = true;
    for (const auto &repo : plan.pruned) {
        std::error_code ec;
        fs::remove_all(repo.path, ec);
        if (ec) {
            std::cerr << "Error: cannot delete repo `" << repo.label
                      << "`: " << ec.message() << '\n';
            pruned = false;
        }
    }
    return pruned;
}
} // namespace

int run_sync(const SyncOptions &options) {
    const SyncObservation observation = observe(options);
    const SyncPlan plan = plan_sync(observation, options);
    if (options.dry_run) {
        std::cout << render_sync_plan(plan, options.quiet);
        return has_errors(plan) ? 1 : 0;
    }

    const bool pruned = prune_repos(plan);
    std::vector<std::optional<std::size_t>> parents;
    parents.reserve(plan.repos.size());
    for (const auto &repo : plan.repos) {
        parents.push_back(repo.parent);
    }
    const int exit_code = run_repos(
        observation.trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Repository synced",
            .parents = parents,
        },
        [&](RepoJob &job) {
            sync_repository(job, plan, options.timeout_seconds);
        });
    return pruned ? exit_code : 1;
}
