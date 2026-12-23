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
#include "util/cancellation.hpp"
#include "util/command_options.hpp"
#include "util/constants.hpp"
#include "vcs/git_manager.hpp"
#include <CLI/CLI.hpp>
#include <algorithm>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace {
struct Command {
    CLI::App *app;
    std::function<int()> run;
};

struct FindOptions {
    std::vector<std::string> paths;
    std::string save_path;
    int min_depth = 0;
    int max_depth = UNLIMITED_DEPTH;
};

CLI::App *add_command(
    CLI::App &app,
    const std::string &name,
    const std::string &alias,
    const std::string &description) {
    return app.add_subcommand(name, description)->alias(alias);
}

CLI::Range non_negative() {
    return {0, std::numeric_limits<int>::max(), "NONNEGATIVE"};
}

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

void add_config_option(CLI::App *command, std::string &config_file) {
    command->add_option("--config,-c", config_file, "config file")
        ->type_name("file");
}

void add_root_option(
    CLI::App *command,
    std::vector<std::string> &root_patterns) {
    command->add_option("--root,-r", root_patterns, "tree root pattern")
        ->type_name("pattern");
}

void add_source_options(CLI::App *command, RepositorySelector &selector) {
    add_config_option(command, selector.config_file);
    command
        ->add_option(
            "--find,-f",
            selector.find_paths,
            "find repositories in paths")
        ->type_name("dir")
        ->excludes("--config");
}

void add_filter_options(CLI::App *command, RepositorySelector &selector) {
    add_root_option(command, selector.root_patterns);
    command
        ->add_option(
            "--name,-n",
            selector.name_patterns,
            "filter by repository name pattern")
        ->type_name("pattern");
    add_depth_options(command, selector.min_depth, selector.max_depth);
}

void add_jobs_option(CLI::App *command, int &jobs) {
    command->add_option("--jobs,-j", jobs, "number of jobs")
        ->type_name("N")
        ->check(non_negative());
}

void add_quiet_flag(CLI::App *command, bool &quiet) {
    command->add_flag("--quiet,-q", quiet, "omit mrm status output");
}

void add_timeout_option(CLI::App *command, int &timeout_seconds) {
    command
        ->add_option(
            "--timeout,-T",
            timeout_seconds,
            "seconds a server may stay silent (0 = no limit)")
        ->type_name("seconds")
        ->check(non_negative());
}

void add_dry_run_flag(CLI::App *command, bool &dry_run) {
    command->add_flag("--dry-run,-d", dry_run, "perform a dry run");
}

template <typename Options>
Command selecting_command(
    CLI::App *command,
    const std::shared_ptr<Options> &options,
    int (*run)(const Options &)) {
    return {
        .app = command,
        .run =
            [options, run] {
                const RepositorySelector &selector = options->selector;
                return depth_range_valid(selector.min_depth, selector.max_depth)
                           ? run(*options)
                           : 1;
            },
    };
}

Command add_sync(CLI::App &app, int &timeout_seconds) {
    CLI::App *command =
        add_command(app, "sync", "sy", "Synchronize repositories");
    const auto options = std::make_shared<SyncOptions>();
    add_config_option(command, options->config_file);
    add_jobs_option(command, options->jobs);
    add_quiet_flag(command, options->quiet);
    add_timeout_option(command, timeout_seconds);
    command->add_flag(
        "--prune-remotes,-R",
        options->prune_remotes,
        "prune remotes");
    command->add_flag(
        "--prune-branches,-B",
        options->prune_branches,
        "prune branches");
    command->add_flag(
        "--prune-repos,-P",
        options->prune_repos,
        "prune repositories");
    command->add_flag_callback(
        "--prune,-p",
        [options] {
            options->prune_remotes = true;
            options->prune_branches = true;
            options->prune_repos = true;
        },
        "prune all");
    add_dry_run_flag(command, options->dry_run);
    add_root_option(command, options->root_patterns);
    return {
        .app = command,
        .run = [options] { return run_sync(*options); },
    };
}

Command add_list(CLI::App &app) {
    CLI::App *command = add_command(app, "list", "ls", "List repositories");
    const auto options = std::make_shared<ListOptions>();
    add_source_options(command, options->selector);
    add_filter_options(command, options->selector);
    command->add_flag(
        "--summary,-s",
        options->summary_mode,
        "display summary of trees with repository counts");
    add_quiet_flag(command, options->quiet);
    return selecting_command(command, options, run_list);
}

Command add_find(CLI::App &app) {
    CLI::App *command = add_command(app, "find", "fn", "Find repositories");
    const auto options = std::make_shared<FindOptions>();
    command->add_option("paths", options->paths, "paths")->type_name("dir");
    CLI::Option *save = command->add_option(
        "--save,-s",
        options->save_path,
        "save results to file");
    save->type_name("file")->expected(0, 1);
    add_depth_options(command, options->min_depth, options->max_depth);
    return {
        .app = command,
        .run =
            [options, save] {
                if (!depth_range_valid(
                        options->min_depth,
                        options->max_depth)) {
                    return 1;
                }
                if (save->count() > 0 && options->save_path.empty()) {
                    options->save_path = DEFAULT_CONFIG_FILE;
                }
                return run_find(
                    options->paths,
                    options->save_path,
                    options->min_depth,
                    options->max_depth);
            },
    };
}

Command add_diff(CLI::App &app) {
    CLI::App *command =
        add_command(app, "diff", "di", "Show changes between config and disk");
    const auto options = std::make_shared<DiffOptions>();
    add_config_option(command, options->config_file);
    add_depth_options(command, options->min_depth, options->max_depth);
    return {
        .app = command,
        .run =
            [options] {
                return depth_range_valid(options->min_depth, options->max_depth)
                           ? run_diff(*options)
                           : 1;
            },
    };
}

Command add_status(CLI::App &app) {
    CLI::App *command =
        add_command(app, "status", "st", "Show repository status");
    const auto options = std::make_shared<StatusOptions>();
    add_source_options(command, options->selector);
    add_filter_options(command, options->selector);
    command->add_flag(
        "--modified,-m",
        options->modified_only,
        "show only modified repositories");
    add_jobs_option(command, options->jobs);
    add_quiet_flag(command, options->quiet);
    return selecting_command(command, options, run_status);
}

Command add_update(CLI::App &app, int &timeout_seconds) {
    CLI::App *command = add_command(app, "update", "up", "Update repositories");
    const auto options = std::make_shared<UpdateOptions>();
    add_source_options(command, options->selector);
    add_jobs_option(command, options->jobs);
    add_quiet_flag(command, options->quiet);
    add_timeout_option(command, timeout_seconds);
    add_filter_options(command, options->selector);
    return selecting_command(command, options, run_update);
}

Command add_remotesync(CLI::App &app, int &timeout_seconds) {
    CLI::App *command =
        add_command(app, "remotesync", "rs", "Sync between remotes");
    const auto options = std::make_shared<RemoteSyncOptions>();
    add_source_options(command, options->selector);
    command->add_option("--source,-s", options->source_remote, "source remote")
        ->required()
        ->type_name("name");
    command->add_option("--target,-t", options->target_remote, "target remote")
        ->required()
        ->type_name("name");
    command->add_option("--branch,-b", options->branches, "branch name")
        ->required()
        ->type_name("name");
    add_dry_run_flag(command, options->dry_run);
    add_jobs_option(command, options->jobs);
    add_quiet_flag(command, options->quiet);
    add_timeout_option(command, timeout_seconds);
    add_filter_options(command, options->selector);
    return selecting_command(command, options, run_remotesync);
}

Command add_exec(CLI::App &app) {
    CLI::App *command =
        add_command(app, "exec", "ex", "Execute command in repositories");
    command->footer(R"(

Available placeholders:
{path}  -  full absolute path to repository
{name}  -  repository name
{root}  -  tree root path)");
    const auto options = std::make_shared<ExecutionOptions>();
    command->add_option("--command,-m", options->command, "command to run")
        ->required()
        ->type_name("command");
    add_source_options(command, options->selector);
    add_filter_options(command, options->selector);
    add_jobs_option(command, options->jobs);
    add_quiet_flag(command, options->quiet);
    return selecting_command(command, options, run_exec);
}

Command add_init(CLI::App &app) {
    CLI::App *command = add_command(app, "init", "in", "Initialize workspace");
    const auto options = std::make_shared<InitOptions>();
    command
        ->add_option(
            "--repos-path",
            options->repos_path,
            "repositories directory")
        ->type_name("path");
    return {
        .app = command,
        .run = [options] { return run_init(*options); },
    };
}

int print_completion(CLI::App &app, const std::string &shell) {
    try {
        std::cout << generate_script(app, shell);
    } catch (const std::exception &ex) {
        std::cerr << ex.what() << "\n";
        return 1;
    }
    return 0;
}

Command add_completion(CLI::App &app) {
    CLI::App *command =
        add_command(app, "completion", "co", "Generate completion");
    const auto shell = std::make_shared<std::string>();
    command->add_option("shell", *shell, "Shell type")
        ->required()
        ->check(CLI::IsMember({"bash", "zsh", "spec"}));
    return {
        .app = command,
        .run = [&app, shell] { return print_completion(app, *shell); },
    };
}
} // namespace

int parse_cli(int argc, char **argv) {
    CLI::App app("multi-repo-manager", "mrm");
    app.require_subcommand(0, 1);
    int timeout_seconds = DEFAULT_TIMEOUT;
    const std::vector<Command> commands = {
        add_sync(app, timeout_seconds),
        add_list(app),
        add_find(app),
        add_diff(app),
        add_status(app),
        add_update(app, timeout_seconds),
        add_remotesync(app, timeout_seconds),
        add_exec(app),
        add_init(app),
        add_completion(app),
    };

    if (argc <= 1) {
        return app.exit(CLI::CallForHelp());
    }

    try {
        app.parse(argc, argv);
        if (app.get_subcommands().empty()) {
            throw CLI::RequiredError::Subcommand(1);
        }
    } catch (const CLI::ParseError &e) {
        return app.exit(e);
    }

    GitManager::set_server_timeout(timeout_seconds);
    const CancelScope cancel_scope;
    try {
        return std::ranges::find(
                   commands,
                   app.get_subcommands().front(),
                   &Command::app)
            ->run();
    } catch (const std::exception &) {
        throw_if_cancelled();
        throw;
    }
}
