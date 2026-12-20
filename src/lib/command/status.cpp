#include "command/status.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "vcs/git_manager.hpp"

int run_status(const StatusOptions &options) {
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
            .success_message = "Status collected",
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
