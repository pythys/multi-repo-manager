#include "command/sync.hpp"
#include "command/repo_run.hpp"
#include "command/staged_clone.hpp"
#include "command/sync_action.hpp"
#include "command/sync_plan.hpp"
#include "core/tree.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "persistence/duplicates.hpp"
#include "util/cancellation.hpp"
#include "util/common.hpp"
#include "util/directory_identity.hpp"
#include "util/unique_directory.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {
namespace fs = std::filesystem;

bool is_absent(const std::string &path) {
    try {
        return !GitManager::is_repo(path);
    } catch (const std::exception &) {
        return false;
    }
}

void observe_repos(
    const Tree &tree,
    DirectoryIdentities &identities,
    SyncObservation &observation) {
    for (const auto &repo : tree.repos) {
        const std::string path = construct_repo_path(tree.path, repo.name);
        try {
            observation.resolved_paths[path] = identities.identify(path);
            if (GitManager::is_repo(path)) {
                RepoState &state = observation.repos_on_disk[path];
                state.remotes = GitManager::get_remotes(path);
                state.branches = GitManager::get_local_branches(path);
            }
        } catch (const std::exception &e) {
            observation.repos_on_disk[path].error = e.what();
        }
    }
}

void observe_missing(
    const Tree &tree,
    DirectoryIdentities &identities,
    std::map<std::string, std::string> &missing) {
    for (const auto &repo : tree.repos) {
        const std::string path = construct_repo_path(tree.path, repo.name);
        if (is_absent(path)) {
            missing.emplace(identities.identify_or_spell(path), repo.name);
        }
    }
}

HeldPath read_held(
    const std::string &label,
    const fs::path &path,
    DirectoryIdentities &identities) {
    std::set<std::string> depends_on;
    const auto depend_on = [&](const fs::path &dependency) {
        const auto lineage = identities.lineage(dependency);
        depends_on.insert(lineage.begin(), lineage.end());
    };
    depend_on(path);
    for (fs::path parent = path.parent_path(); parent.has_relative_path();
         parent = parent.parent_path()) {
        depend_on(parent);
    }
    if (GitManager::is_repo(path.string())) {
        std::ranges::for_each(
            GitManager::get_history_paths(path.string()),
            depend_on);
    }
    return {
        .label = label,
        .path = identities.identify(path),
        .depends_on = {depends_on.begin(), depends_on.end()},
    };
}

HeldPath observe_held(
    const std::string &label,
    const fs::path &path,
    DirectoryIdentities &identities) {
    try {
        return read_held(label, path, identities);
    } catch (const std::exception &e) {
        return {
            .label = label,
            .path = path.string(),
            .depends_on = {},
            .error = e.what(),
        };
    }
}

void observe_declared(
    const Tree &tree,
    DirectoryIdentities &identities,
    SyncObservation &observation) {
    for (const auto &repo : tree.repos) {
        observation.held.push_back(observe_held(
            construct_repo_path(tree.root, repo.name),
            construct_repo_path(tree.path, repo.name),
            identities));
    }
}

SyncObservation observe(const SyncOptions &options) {
    const std::vector<Tree> declared = get_config(options.config_file);
    const std::vector<Tree> all_trees = list_parents_first(declared);
    DirectoryIdentities identities;
    SyncObservation observation;
    observation.duplicates = find_duplicates(declared, identities);
    observation.trees = filter_trees_by_root(all_trees, options.root_patterns);
    for (const auto &tree : observation.trees) {
        observe_repos(tree, identities, observation);
    }
    for (const auto &tree : all_trees) {
        if (filter_trees_by_root({tree}, options.root_patterns).empty()) {
            observe_missing(tree, identities, observation.missing_out_of_scope);
        }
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
            fs::canonical(config.parent_path()) / config.filename(),
            identities));
    }
    for (const auto &tree : all_trees) {
        observe_declared(tree, identities, observation);
    }
    for (const auto &tree : observation.trees) {
        for (const auto &repo : find_repos(tree.path)) {
            const fs::path path = construct_repo_path(tree.path, repo.name);
            observation.found.push_back(
                FoundRepo{
                    .label = construct_repo_path(tree.root, repo.name),
                    .path = identities.identify(path),
                    .inside = identities.lineage(path),
                });
        }
    }
    return observation;
}

void sync_repository(RepoJob &job, const SyncPlan &plan, bool planned_on_disk) {
    const bool on_disk = GitManager::is_repo(job.path());
    const RepoJob *parent = job.parent();
    if (!on_disk && parent != nullptr && parent->failed() &&
        is_absent(parent->path())) {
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
    if (on_disk != planned_on_disk) {
        job.fail(
            on_disk ? "Changed during sync: a repository is now on disk"
                    : "Changed during sync: the repository is no longer on "
                      "disk");
        return;
    }
    job.info(on_disk ? "Updating repository" : "Cloning repository");
    if (on_disk) {
        for (const auto &action : repo_plan->actions) {
            throw_if_cancelled();
            apply_action(job.path(), action, false);
        }
    } else {
        clone_repository(job.path(), repo_plan->actions);
    }
    for (const auto &kept : repo_plan->kept) {
        job.warn("Keeping " + kept);
    }
}

std::error_code delete_repo(const fs::path &path) {
    std::error_code ec;
    if (!is_staging(path)) {
        fs::remove_all(path, ec);
        return ec;
    }
    try {
        const UniqueDirectory claim(path.parent_path(), STAGING_PREFIX);
        const fs::path claimed = claim.path() / "clone";
        fs::rename(path, claimed);
        fs::remove_all(claimed);
    } catch (const fs::filesystem_error &e) {
        ec = e.code();
    }
    return ec == std::errc::no_such_file_or_directory ? std::error_code{} : ec;
}

std::optional<std::string>
find_holder(const Holders &holders, const std::string &path) {
    const auto holder = std::ranges::find_if(holders, [&](const auto &held) {
        return may_be_same_directory(held.first, path);
    });
    return holder == holders.end() ? std::nullopt
                                   : std::optional(holder->second);
}
} // namespace

bool prune_repos(const SyncPlan &plan) {
    const auto warn = [](const std::string &kept) {
        std::cerr << "Warning: keeping " << kept << '\n';
    };
    if (!plan.prune_errors.empty()) {
        for (const auto &error : plan.prune_errors) {
            std::cerr << "Error: " << error << '\n';
        }
        return false;
    }
    std::ranges::for_each(plan.kept, warn);
    bool pruned = true;
    for (const auto &repo : plan.pruned) {
        if (cancel_requested()) {
            break;
        }
        if (const auto holder = find_holder(plan.holders, repo.path)) {
            warn(kept_message(repo.label, *holder));
            continue;
        }
        if (const std::error_code ec = delete_repo(repo.path)) {
            std::cerr << "Error: cannot delete repo `" << repo.label
                      << "`: " << ec.message() << '\n';
            pruned = false;
        }
    }
    return pruned;
}

int run_sync(const SyncOptions &options) {
    const SyncObservation observation = observe(options);
    const SyncPlan plan = plan_sync(observation, options);
    if (options.dry_run) {
        std::cout << render_sync_plan(plan, options.quiet);
        return has_errors(plan) ? 1 : 0;
    }

    const bool pruned = [&] {
        const CancelNotice notice;
        return prune_repos(plan);
    }();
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
            sync_repository(
                job,
                plan,
                observation.repos_on_disk.contains(job.path()));
        });
    return pruned || exit_code == CANCELLED_EXIT_CODE ? exit_code : 1;
}
