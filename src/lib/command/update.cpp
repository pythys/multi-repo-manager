#include "command/update.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "util/common.hpp"
#include "vcs/git_manager.hpp"
#include <stdexcept>
#include <string>

namespace {
void update_repo(RepoJob &job) {
    job.info("Updating repository");
    if (!find_current_branch(GitManager::get_branches(job.path()))) {
        throw std::runtime_error(
            "No tracked current branch in " +
            construct_repo_path(job.tree().root, job.repo().name));
    }
    const auto summary_lines = GitManager::fast_forward(job.path());
    for (const auto &line : summary_lines) {
        job.output(line);
    }
}
} // namespace

int run_update(const UpdateOptions &options) {
    const auto [trees, duplicates] = select_repos(options.selector);

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Finished updating repository",
            .errors = duplicates,
        },
        update_repo);
}
