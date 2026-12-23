#include "command/status.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "vcs/git_manager.hpp"

int run_status(const StatusOptions &options) {
    const auto [trees, duplicates] = select_repos(options.selector);

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Status collected",
            .errors = duplicates,
        },
        [&](RepoJob &job) {
            job.info("Collecting status");
            const auto status = GitManager::get_status(job.path());
            for (const auto &message : status.messages) {
                job.output(message);
            }
            if (options.modified_only && !status.has_changes) {
                job.hide_on_success();
            }
        });
}
