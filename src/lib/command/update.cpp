#include "command/update.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "util/common.hpp"
#include "vcs/git_manager.hpp"
#include <stdexcept>
#include <string>

namespace {
void update_repo(RepoJob &job, int timeout_seconds) {
    job.info("Updating repository");
    if (!find_current_branch(GitManager::get_branches(job.path()))) {
        throw std::runtime_error(
            "No tracked current branch in " +
            construct_repo_path(job.tree().root, job.repo().name));
    }
    const auto summary_lines =
        GitManager::fast_forward(job.path(), timeout_seconds);
    for (const auto &line : summary_lines) {
        job.output(line);
    }
}
} // namespace

int run_update(const UpdateOptions &options) {
    const auto trees = load_trees(
        options.selector.config_file,
        options.selector.find_paths,
        options.selector.root_patterns,
        options.selector.name_patterns,
        options.selector.min_depth,
        options.selector.max_depth);

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Finished updating repository",
        },
        [&](RepoJob &job) { update_repo(job, options.timeout_seconds); });
}
