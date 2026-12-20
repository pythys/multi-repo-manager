#include "cli.hpp"
#include "command/completion.hpp"
#include "command/diff.hpp"
#include "command/exec.hpp"
#include "command/find.hpp"
#include "command/init.hpp"
#include "command/list.hpp"
#include "command/remotesync.hpp"
#include "command/status.hpp"
#include "command/sync.hpp"
#include "command/update.hpp"
#include "persistence/config.hpp"
#include "util/command_options.hpp"
#include "util/constants.hpp"
#include <CLI/CLI.hpp>
#include <iostream>
#include <string>
#include <vector>

namespace {
void add_depth_options(CLI::App *command, int &min_depth, int &max_depth) {
    command->add_option("--mindepth,-l", min_depth, "minimum repository depth")
        ->type_name("N");
    command->add_option("--maxdepth,-L", max_depth, "maximum repository depth")
        ->type_name("N");
}

bool depth_range_valid(int min_depth, int max_depth) {
    if (min_depth < 0 || max_depth < 0) {
        std::cerr << "Error: depth values must be non-negative.\n";
        return false;
    }
    if (min_depth > max_depth) {
        std::cerr << "Error: --mindepth must not exceed --maxdepth.\n";
        return false;
    }
    return true;
}
} // namespace

int parse_cli(int argc, char **argv) {
    CLI::App app("multi-repo-manager", "mrm");
    std::string config_file = "mrm.yml";

    CLI::App *sync = app.add_subcommand("sync", "Synchronize repositories");
    sync->alias("sy");
    sync->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    int sync_jobs = 0;
    sync->add_option("--jobs,-j", sync_jobs, "number of jobs")->type_name("N");
    bool sync_quiet = false;
    sync->add_flag("--quiet,-q", sync_quiet, "omit mrm status output");
    int sync_timeout_seconds = DEFAULT_TIMEOUT;
    sync->add_option(
            "--timeout,-T",
            sync_timeout_seconds,
            "network operation timeout in seconds (0 = no timeout)")
        ->type_name("seconds");
    bool prune_remotes = false;
    sync->add_flag("--prune-remotes,-R", prune_remotes, "prune remotes");
    bool prune_branches = false;
    sync->add_flag("--prune-branches,-B", prune_branches, "prune branches");
    bool prune_repos = false;
    sync->add_flag("--prune-repos,-P", prune_repos, "prune repositories");
    bool prune_all = false;
    sync->add_flag("--prune,-p", prune_all, "prune all");
    bool sync_dry_run = false;
    sync->add_flag("--dry-run,-d", sync_dry_run, "perform a dry run");
    std::vector<std::string> sync_root_patterns;
    sync->add_option("--root,-r", sync_root_patterns, "root tree pattern")
        ->type_name("pattern");

    CLI::App *list = app.add_subcommand("list", "List repositories");
    list->alias("ls");
    list->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    std::vector<std::string> list_find_paths;
    list->add_option("--find,-f", list_find_paths, "find repositories in paths")
        ->type_name("dir");
    std::vector<std::string> list_root_patterns;
    list->add_option("--root,-r", list_root_patterns, "root tree pattern")
        ->type_name("pattern");
    std::vector<std::string> list_name_patterns;
    list->add_option(
            "--name,-n",
            list_name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    int list_min_depth = 0;
    int list_max_depth = UNLIMITED_DEPTH;
    add_depth_options(list, list_min_depth, list_max_depth);
    bool list_summary_mode = false;
    list->add_flag(
        "--summary,-s",
        list_summary_mode,
        "display summary of trees with repository counts");
    bool list_quiet = false;
    list->add_flag("--quiet,-q", list_quiet, "omit mrm status output");

    CLI::App *find = app.add_subcommand("find", "Find repositories");
    find->alias("fn");
    std::vector<std::string> find_paths;
    find->add_option("paths", find_paths, "paths")->type_name("dir");
    std::string save_path;
    CLI::Option *save_option =
        find->add_option("--save,-s", save_path, "save results to file")
            ->type_name("file")
            ->expected(0, 1);
    int find_min_depth = 0;
    int find_max_depth = UNLIMITED_DEPTH;
    add_depth_options(find, find_min_depth, find_max_depth);

    CLI::App *diff =
        app.add_subcommand("diff", "Show changes between config and disk");
    diff->alias("di");
    diff->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    int diff_min_depth = 0;
    int diff_max_depth = UNLIMITED_DEPTH;
    add_depth_options(diff, diff_min_depth, diff_max_depth);

    CLI::App *status = app.add_subcommand("status", "Show repository status");
    status->alias("st");
    status->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    std::vector<std::string> status_find_paths;
    status
        ->add_option(
            "--find,-f",
            status_find_paths,
            "find repositories in paths")
        ->type_name("dir");
    std::vector<std::string> status_root_patterns;
    status->add_option("--root,-r", status_root_patterns, "root tree pattern")
        ->type_name("pattern");
    std::vector<std::string> status_name_patterns;
    status
        ->add_option(
            "--name,-n",
            status_name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    int status_min_depth = 0;
    int status_max_depth = UNLIMITED_DEPTH;
    add_depth_options(status, status_min_depth, status_max_depth);
    bool status_modified_only = false;
    status->add_flag(
        "--modified,-m",
        status_modified_only,
        "show only modified repositories");
    int status_jobs = 0;
    status->add_option("--jobs,-j", status_jobs, "number of jobs")
        ->type_name("N");
    bool status_quiet = false;
    status->add_flag("--quiet,-q", status_quiet, "omit mrm status output");

    CLI::App *update = app.add_subcommand("update", "Update repositories");
    update->alias("up");
    update->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    std::vector<std::string> update_find_paths;
    update
        ->add_option(
            "--find,-f",
            update_find_paths,
            "find repositories in paths")
        ->type_name("dir");
    int update_jobs = 0;
    update->add_option("--jobs,-j", update_jobs, "number of jobs")
        ->type_name("N");
    bool update_quiet = false;
    update->add_flag("--quiet,-q", update_quiet, "omit mrm status output");
    int update_timeout_seconds = DEFAULT_TIMEOUT;
    update
        ->add_option(
            "--timeout,-T",
            update_timeout_seconds,
            "network operation timeout in seconds (0 = no timeout)")
        ->type_name("seconds");
    std::vector<std::string> update_root_patterns;
    update->add_option("--root,-r", update_root_patterns, "root tree pattern")
        ->type_name("pattern");
    std::vector<std::string> update_name_patterns;
    update
        ->add_option(
            "--name,-n",
            update_name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    int update_min_depth = 0;
    int update_max_depth = UNLIMITED_DEPTH;
    add_depth_options(update, update_min_depth, update_max_depth);

    CLI::App *remotesync =
        app.add_subcommand("remotesync", "Sync between remotes");
    remotesync->alias("rs");
    remotesync->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    std::vector<std::string> remotesync_find_paths;
    remotesync
        ->add_option(
            "--find,-f",
            remotesync_find_paths,
            "find repositories in paths")
        ->type_name("dir");
    std::string remotesync_source;
    remotesync->add_option("--source,-s", remotesync_source, "source remote")
        ->required()
        ->type_name("name");
    std::string remotesync_target;
    remotesync->add_option("--target,-t", remotesync_target, "target remote")
        ->required()
        ->type_name("name");
    std::vector<std::string> remotesync_branches;
    remotesync->add_option("--branch,-b", remotesync_branches, "branch name")
        ->required()
        ->type_name("name");
    bool remotesync_dry_run = false;
    remotesync->add_flag(
        "--dry-run,-d",
        remotesync_dry_run,
        "perform a dry run");
    int remotesync_jobs = 0;
    remotesync->add_option("--jobs,-j", remotesync_jobs, "number of jobs")
        ->type_name("N");
    bool remotesync_quiet = false;
    remotesync->add_flag(
        "--quiet,-q",
        remotesync_quiet,
        "omit mrm status output");
    int remotesync_timeout_seconds = DEFAULT_TIMEOUT;
    remotesync
        ->add_option(
            "--timeout,-T",
            remotesync_timeout_seconds,
            "network operation timeout in seconds (0 = no timeout)")
        ->type_name("seconds");
    std::vector<std::string> remotesync_root_patterns;
    remotesync
        ->add_option("--root,-r", remotesync_root_patterns, "root tree pattern")
        ->type_name("pattern");
    std::vector<std::string> remotesync_name_patterns;
    remotesync
        ->add_option(
            "--name,-n",
            remotesync_name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    int remotesync_min_depth = 0;
    int remotesync_max_depth = UNLIMITED_DEPTH;
    add_depth_options(remotesync, remotesync_min_depth, remotesync_max_depth);

    CLI::App *exec =
        app.add_subcommand("exec", "Execute command in repositories");
    exec->alias("ex");
    exec->footer(R"(

Available placeholders:
{path}  -  full absolute path to repository
{name}  -  repository name
{root}  -  tree root path)");
    std::string custom_command;
    exec->add_option("--command,-m", custom_command, "command to run")
        ->required()
        ->type_name("command");
    exec->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
    std::vector<std::string> exec_find_paths;
    exec->add_option("--find,-f", exec_find_paths, "find repositories in paths")
        ->type_name("dir");
    std::vector<std::string> exec_root_patterns;
    exec->add_option("--root,-r", exec_root_patterns, "root tree pattern")
        ->type_name("pattern");
    std::vector<std::string> exec_name_patterns;
    exec->add_option(
            "--name,-n",
            exec_name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    int exec_min_depth = 0;
    int exec_max_depth = UNLIMITED_DEPTH;
    add_depth_options(exec, exec_min_depth, exec_max_depth);
    int exec_jobs = 0;
    exec->add_option("--jobs,-j", exec_jobs, "number of jobs")->type_name("N");
    bool exec_quiet = false;
    exec->add_flag("--quiet,-q", exec_quiet, "omit mrm status output");

    CLI::App *init = app.add_subcommand("init", "Initialize workspace");
    init->alias("in");
    std::string repos_path = "r";
    init->add_option("--repos-path", repos_path, "repositories directory")
        ->type_name("path");

    CLI::App *completion =
        app.add_subcommand("completion", "Generate completion");
    completion->alias("co");
    std::string completion_shell;
    completion->add_option("shell", completion_shell, "Shell type")
        ->required()
        ->check(CLI::IsMember({"bash", "zsh", "spec"}));

    if (argc <= 1) {
        return app.exit(CLI::CallForHelp());
    }

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError &e) {
        return app.exit(e);
    }

    const bool depth_valid =
        depth_range_valid(list_min_depth, list_max_depth) &&
        depth_range_valid(find_min_depth, find_max_depth) &&
        depth_range_valid(diff_min_depth, diff_max_depth) &&
        depth_range_valid(status_min_depth, status_max_depth) &&
        depth_range_valid(update_min_depth, update_max_depth) &&
        depth_range_valid(remotesync_min_depth, remotesync_max_depth) &&
        depth_range_valid(exec_min_depth, exec_max_depth);
    if (!depth_valid) {
        return 1;
    }

    const bool has_find = !status_find_paths.empty() ||
                          !update_find_paths.empty() ||
                          !remotesync_find_paths.empty() ||
                          !exec_find_paths.empty() || !list_find_paths.empty();

    if (*sync && has_find) {
        std::cerr << "Error: sync command does not support --find.\n";
        std::cerr << "Use --config instead.\n";
        return 1;
    }

    if (*sync) {
        const bool should_prune_remotes = prune_all || prune_remotes;
        const bool should_prune_branches = prune_all || prune_branches;
        const bool should_prune_repos = prune_all || prune_repos;
        SyncOptions options{
            .config_file = config_file,
            .root_patterns = sync_root_patterns,
            .prune_remotes = should_prune_remotes,
            .prune_branches = should_prune_branches,
            .prune_repos = should_prune_repos,
            .dry_run = sync_dry_run,
            .jobs = sync_jobs,
            .timeout_seconds = sync_timeout_seconds,
            .quiet = sync_quiet,
        };
        return run_sync(options);
    }

    if (*list) {
        ListOptions options{
            .selector =
                {
                    .config_file = config_file,
                    .find_paths = list_find_paths,
                    .root_patterns = list_root_patterns,
                    .name_patterns = list_name_patterns,
                    .min_depth = list_min_depth,
                    .max_depth = list_max_depth,
                },
            .summary_mode = list_summary_mode,
            .quiet = list_quiet,
        };
        return run_list(options);
    }

    if (*find) {
        if (save_option->count() > 0 && save_path.empty()) {
            save_path = "mrm.yml";
        }
        return run_find(find_paths, save_path, find_min_depth, find_max_depth);
    }

    if (*diff) {
        return run_diff(
            DiffOptions{
                .config_file = config_file,
                .min_depth = diff_min_depth,
                .max_depth = diff_max_depth,
            });
    }

    if (*status) {
        StatusOptions options{
            .selector =
                {
                    .config_file = config_file,
                    .find_paths = status_find_paths,
                    .root_patterns = status_root_patterns,
                    .name_patterns = status_name_patterns,
                    .min_depth = status_min_depth,
                    .max_depth = status_max_depth,
                },
            .modified_only = status_modified_only,
            .jobs = status_jobs,
            .quiet = status_quiet,
        };
        return run_status(options);
    }

    if (*update) {
        UpdateOptions options{
            .selector =
                {
                    .config_file = config_file,
                    .find_paths = update_find_paths,
                    .root_patterns = update_root_patterns,
                    .name_patterns = update_name_patterns,
                    .min_depth = update_min_depth,
                    .max_depth = update_max_depth,
                },
            .jobs = update_jobs,
            .timeout_seconds = update_timeout_seconds,
            .quiet = update_quiet,
        };
        return run_update(options);
    }

    if (*remotesync) {
        RemoteSyncOptions options{
            .selector =
                {
                    .config_file = config_file,
                    .find_paths = remotesync_find_paths,
                    .root_patterns = remotesync_root_patterns,
                    .name_patterns = remotesync_name_patterns,
                    .min_depth = remotesync_min_depth,
                    .max_depth = remotesync_max_depth,
                },
            .source_remote = remotesync_source,
            .target_remote = remotesync_target,
            .branches = remotesync_branches,
            .dry_run = remotesync_dry_run,
            .jobs = remotesync_jobs,
            .timeout_seconds = remotesync_timeout_seconds,
            .quiet = remotesync_quiet,
        };
        return run_remotesync(options);
    }

    if (*exec) {
        ExecutionOptions options{
            .selector =
                {
                    .config_file = config_file,
                    .find_paths = exec_find_paths,
                    .root_patterns = exec_root_patterns,
                    .name_patterns = exec_name_patterns,
                    .min_depth = exec_min_depth,
                    .max_depth = exec_max_depth,
                },
            .command = custom_command,
            .jobs = exec_jobs,
            .quiet = exec_quiet,
        };
        return run_exec(options);
    }

    if (*completion) {
        try {
            std::cout << generate_script(app, completion_shell);
        } catch (const std::exception &ex) {
            std::cerr << ex.what() << "\n";
            return 1;
        }
        return 0;
    }

    if (*init) {
        InitOptions options{.repos_path = repos_path};
        return run_init(options);
    }

    return 0;
}
