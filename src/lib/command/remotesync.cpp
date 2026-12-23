#include "command/remotesync.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "util/cancellation.hpp"
#include "util/constants.hpp"
#include "vcs/git_manager.hpp"
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
struct Source {
    std::string label;
    std::string revision;
};

std::optional<Source> find_source(
    const std::string &repo_path,
    const std::string &branch,
    const RemoteSyncOptions &options) {
    const auto commit =
        GitManager::fetch_branch(repo_path, options.source_remote, branch);
    if (commit) {
        return Source{
            .label = options.source_remote + "/" + branch,
            .revision = *commit,
        };
    }
    if (GitManager::branch_exists(repo_path, branch)) {
        return Source{
            .label = "local " + branch,
            .revision = std::string(BRANCH_PREFIX) + branch,
        };
    }
    return std::nullopt;
}

BranchSyncState compare_with_target(
    const std::string &repo_path,
    const std::string &branch,
    const Source &source,
    const RemoteSyncOptions &options) {
    const auto target =
        GitManager::fetch_branch(repo_path, options.target_remote, branch);
    return target ? GitManager::compare_branches(
                        repo_path,
                        source.revision,
                        *target)
                  : BranchSyncState::SOURCE_AHEAD;
}

void sync_branch(
    RepoJob &job,
    const std::string &branch,
    const RemoteSyncOptions &options) {
    const std::string repo_path = job.path();
    const std::string label = "[" + branch + "] ";
    const auto source = find_source(repo_path, branch, options);
    if (!source) {
        job.warn(label + "Missing source branch, skipped");
        return;
    }

    switch (compare_with_target(repo_path, branch, *source, options)) {
    case BranchSyncState::UP_TO_DATE:
        job.output(label + "Already up-to-date");
        return;
    case BranchSyncState::TARGET_AHEAD:
        throw std::runtime_error("Target is ahead; cannot push without merge");
    case BranchSyncState::DIVERGED:
        throw std::runtime_error("Branches diverged; manual merge required");
    case BranchSyncState::SOURCE_AHEAD:
        break;
    }

    if (options.dry_run) {
        job.output(
            label + "DRY-RUN would push " + source->label + " to " +
            options.target_remote + "/" + branch);
        return;
    }
    GitManager::push(
        repo_path,
        options.target_remote,
        source->revision,
        branch);
    job.output(label + "Synced");
}

void sync_remotes(RepoJob &job, const RemoteSyncOptions &options) {
    job.info("Synchronizing remotes");
    if (!GitManager::is_repo(job.path())) {
        throw std::runtime_error("Not a git repository");
    }
    for (const auto &branch : options.branches) {
        try {
            throw_if_cancelled();
            sync_branch(job, branch, options);
        } catch (const Cancelled &) {
            throw;
        } catch (const std::exception &e) {
            job.fail("[" + branch + "] " + e.what());
        }
    }
}
} // namespace

int run_remotesync(const RemoteSyncOptions &options) {
    const auto [trees, duplicates] = select_repos(options.selector);

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Remote sync finished",
            .errors = duplicates,
        },
        [&](RepoJob &job) { sync_remotes(job, options); });
}
