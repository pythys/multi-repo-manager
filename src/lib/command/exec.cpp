#include "command/exec.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "util/common.hpp"
#include <boost/asio.hpp>
#include <boost/process/v1.hpp>
#include <filesystem>
#include <future>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string substitute_placeholders(
    const std::string &command,
    const std::string &repo_path,
    const std::string &repo_name,
    const std::string &tree_root) {
    std::string result = command;
    result = replace_all(result, "{path}", repo_path);
    result = replace_all(result, "{name}", repo_name);
    result = replace_all(result, "{root}", tree_root);
    return result;
}

std::vector<std::string> split_command(const std::string &command) {
    std::vector<std::string> args;
    std::string current;
    bool in_single_quotes = false;
    bool in_double_quotes = false;
    bool escaped = false;

    for (const char ch : command) {
        if (escaped) {
            current.push_back(ch);
            escaped = false;
            continue;
        }

        if (ch == '\\' && !in_single_quotes) {
            escaped = true;
            continue;
        }

        if (ch == '\'' && !in_double_quotes) {
            in_single_quotes = !in_single_quotes;
            continue;
        }

        if (ch == '"' && !in_single_quotes) {
            in_double_quotes = !in_double_quotes;
            continue;
        }

        if (ch == ' ' && !in_single_quotes && !in_double_quotes) {
            if (!current.empty()) {
                args.push_back(current);
                current.clear();
            }
            continue;
        }

        current.push_back(ch);
    }

    if (escaped || in_single_quotes || in_double_quotes) {
        return {};
    }
    if (!current.empty()) {
        args.push_back(current);
    }
    return args;
}

struct ExecResult {
    int exit_code;
    std::vector<std::string> output_lines;
};

ExecResult
execute_in_repo(const std::string &repo_path, const std::string &command) {
    namespace bp = boost::process::v1;
    boost::asio::io_context ioc;
    std::future<std::string> stdout_data;
    std::future<std::string> stderr_data;

    bp::child process(
        command,
        bp::start_dir = repo_path,
        bp::std_out > stdout_data,
        bp::std_err > stderr_data,
        bp::shell,
        ioc);

    ioc.run();
    process.wait();

    std::vector<std::string> output_lines;
    std::istringstream stdout_stream(stdout_data.get());
    std::istringstream stderr_stream(stderr_data.get());

    std::string line;
    while (std::getline(stdout_stream, line)) {
        output_lines.push_back(line);
    }
    while (std::getline(stderr_stream, line)) {
        output_lines.push_back(line);
    }

    return {.exit_code = process.exit_code(), .output_lines = output_lines};
}

void run_command(RepoJob &job, const ExecPlanItem &item) {
    job.info("Executing command");
    if (!std::filesystem::is_directory(item.repo_path)) {
        throw std::runtime_error(
            "Repository directory not found: " + item.repo_path);
    }
    const ExecResult result = execute_in_repo(item.repo_path, item.command);
    for (const auto &line : result.output_lines) {
        job.output(line);
    }
    if (result.exit_code != 0) {
        job.fail(
            "Command failed with code " + std::to_string(result.exit_code));
    }
}
} // namespace

int run_exec(const ExecutionOptions &options) {
    const auto trees = load_trees(
        options.selector.config_file,
        options.selector.find_paths,
        options.selector.root_patterns,
        options.selector.name_patterns,
        options.selector.min_depth,
        options.selector.max_depth);

    const ExecPlanResult plan = plan_exec(options.command, trees);
    if (!plan.error.empty()) {
        std::cerr << plan.error << "\n";
        return 1;
    }

    std::map<std::pair<std::string, std::string>, ExecPlanItem> items;
    for (const auto &item : plan.items) {
        items.emplace(std::pair{item.root, item.repo_name}, item);
    }

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Command completed successfully",
        },
        [&](RepoJob &job) {
            run_command(job, items.at({job.tree().root, job.repo().name}));
        });
}

ExecPlanResult
plan_exec(const std::string &custom_command, const std::vector<Tree> &config) {
    std::vector<ExecPlanItem> items;
    for (const auto &tree : config) {
        for (const auto &repo : tree.repos) {
            const std::string repo_path =
                construct_repo_path(tree.path, repo.name);
            const std::string substituted = substitute_placeholders(
                custom_command,
                repo_path,
                repo.name,
                tree.path);
            if (split_command(substituted).empty()) {
                return {
                    .items = {},
                    .error = "Invalid command syntax: " + custom_command,
                };
            }
            items.push_back(
                ExecPlanItem{
                    .root = tree.root,
                    .repo_name = repo.name,
                    .repo_path = repo_path,
                    .command = substituted,
                });
        }
    }
    return {.items = items, .error = ""};
}
