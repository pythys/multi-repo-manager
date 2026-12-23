#include "command/exec.hpp"
#include "command/process_group.hpp"
#include "command/repo_run.hpp"
#include "persistence/config.hpp"
#include "persistence/duplicates.hpp"
#include "util/cancellation.hpp"
#include "util/common.hpp"
#include <algorithm>
#include <array>
#include <boost/asio.hpp>
#include <boost/process/v1.hpp>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <semaphore>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace {

namespace bp = boost::process::v1;

constexpr std::string_view BLANKS = " \t\r\n";
constexpr std::string_view WORD_BREAKS = " \t\n;&|()";
constexpr std::size_t READ_SIZE = 65536;
constexpr int MAX_READS_AFTER_EXIT = 64;
constexpr std::chrono::milliseconds GROUP_POLL_INTERVAL{10};

struct Placeholder {
    std::string_view text;
    std::string_view reference;
};

constexpr std::array<Placeholder, 3> PLACEHOLDERS{
    Placeholder{.text = "{path}", .reference = "${MRM_PATH}"},
    Placeholder{.text = "{name}", .reference = "${MRM_NAME}"},
    Placeholder{.text = "{root}", .reference = "${MRM_ROOT}"},
};

std::string quoted_reference(std::string_view reference, char scope) {
    if (scope == '"') {
        return std::string(reference);
    }
    const std::string quoted = '"' + std::string(reference) + '"';
    return scope == '\'' ? '\'' + quoted + '\'' : quoted;
}

void track_scope(std::string &scopes, char ch) {
    const char scope = scopes.back();
    if (ch == ')') {
        if (scope == '(' && scopes.size() > 1) {
            scopes.pop_back();
        }
    } else if (ch == scope && ch != '(') {
        scopes.pop_back();
    } else if (
        (ch == '(' || ch == '\'') ? scope != '"' && scope != '\''
                                  : (ch == '"' || ch == '`') && scope != '\'') {
        scopes.push_back(ch);
    }
}

std::string reference_placeholders(std::string_view command) {
    std::string result;
    std::string scopes = "(";
    bool word_start = true;
    while (!command.empty()) {
        const char scope = scopes.back();
        const bool escaped = scope != '\'' && command.starts_with('\\');
        const auto *const placeholder =
            std::ranges::find_if(PLACEHOLDERS, [&](const Placeholder &item) {
                return command.substr(escaped).starts_with(item.text);
            });
        if (placeholder != PLACEHOLDERS.end()) {
            result += escaped && scope == '"' ? "\\\\" : "";
            result += quoted_reference(placeholder->reference, scope);
            command.remove_prefix(escaped + placeholder->text.size());
            word_start = false;
            continue;
        }

        const bool substitution = scope != '\'' && command.starts_with("$(");
        const bool parameter = scope != '\'' && command.starts_with("${");
        const bool comment = word_start && command.starts_with('#');
        const std::size_t size = escaped || substitution || parameter ? 2 : 1;
        const std::string_view token =
            command.substr(0, comment ? command.find('\n') : size);
        result += token;
        command.remove_prefix(token.size());
        if (substitution) {
            scopes.push_back('(');
        } else if (token.size() == 1) {
            track_scope(scopes, token.front());
        }
        word_start = !escaped && scopes.back() != '"' &&
                     scopes.back() != '\'' &&
                     WORD_BREAKS.find(token.back()) != std::string_view::npos;
    }
    return result;
}

struct ExecResult {
    int exit_code;
    std::vector<std::string> output_lines;
    bool cancelled;
};

struct OutputPipe {
    explicit OutputPipe(boost::asio::io_context &context) : pipe(context) {}

    void read() {
        pipe.async_read_some(
            boost::asio::buffer(buffer),
            [this](const boost::system::error_code &error, std::size_t size) {
                text.append(buffer, 0, size);
                if (!error) {
                    read();
                }
            });
    }

    bp::async_pipe pipe;
    std::string buffer = std::string(READ_SIZE, '\0');
    std::string text;
};

template <typename... Properties>
bp::child spawn(ProcessGroup &group, Properties &&...properties) {
    static std::binary_semaphore turn(1);
    turn.acquire();
    const std::shared_ptr<void> release(nullptr, [](void *) {
        turn.release();
    });
    return group.spawn(std::forward<Properties>(properties)...);
}

ExecResult execute(const ExecPlanItem &item) {
    boost::asio::io_context context;
    OutputPipe out(context);
    OutputPipe err(context);
    ProcessGroup group;
    bool exited = false;
    bool cancelled = false;

    bp::child process = spawn(
        group,
        item.command,
        bp::shell,
        bp::start_dir = item.repo_path,
        bp::env["MRM_PATH"] = item.repo_path,
        bp::env["MRM_NAME"] = item.repo_name,
        bp::env["MRM_ROOT"] = item.root_path,
        bp::std_out > out.pipe,
        bp::std_err > err.pipe,
        bp::std_in < bp::null,
        bp::on_exit = [&](int, const std::error_code &) { exited = true; },
        context);

    const auto stop = [&] {
        boost::asio::post(context, [&] {
            if (!exited) {
                cancelled = true;
                group.stop();
            }
        });
    };
    const CancelListener listener([&](CancelLevel level) {
        if (level == CancelLevel::FORCED) {
            group.kill();
        } else {
            stop();
        }
    });
    if (cancel_requested()) {
        stop();
    }

    out.read();
    err.read();
    while (!exited && context.run_one() > 0) {
    }
    process.wait();
    while (cancelled && group.running()) {
        context.poll();
        std::this_thread::sleep_for(GROUP_POLL_INTERVAL);
    }
    for (int i = 0; i < MAX_READS_AFTER_EXIT && context.poll_one() > 0; ++i) {
    }

    std::vector<std::string> output_lines;
    for (const auto *const text : {&out.text, &err.text}) {
        std::istringstream stream(*text);
        std::string line;
        while (std::getline(stream, line)) {
            output_lines.push_back(line);
        }
    }
    return {
        .exit_code = process.exit_code(),
        .output_lines = output_lines,
        .cancelled = cancelled,
    };
}

void run_command(RepoJob &job, const ExecPlanItem &item) {
    job.info("Executing command");
    if (!std::filesystem::is_directory(item.repo_path)) {
        throw std::runtime_error(
            "Repository directory not found: " + item.repo_path);
    }
    const ExecResult result = execute(item);
    for (const auto &line : result.output_lines) {
        job.output(line);
    }
    if (result.cancelled) {
        throw Cancelled();
    }
    if (result.exit_code != 0) {
        job.fail(
            "Command failed with code " + std::to_string(result.exit_code));
    }
}
} // namespace

int run_exec(const ExecutionOptions &options) {
    const auto [trees, duplicates] = select_repos(options.selector);

    const ExecPlanResult plan = plan_exec(options.command, trees);
    if (!plan.error.empty()) {
        std::cerr << plan.error << "\n";
        return 1;
    }

    std::map<RepoKey, ExecPlanItem> items;
    for (const auto &item : plan.items) {
        items.emplace(RepoKey{.root = item.root, .name = item.repo_name}, item);
    }

    return run_repos(
        trees,
        {
            .jobs = options.jobs,
            .quiet = options.quiet,
            .success_message = "Command completed successfully",
            .errors = duplicates,
        },
        [&](RepoJob &job) {
            run_command(
                job,
                items.at({.root = job.tree().root, .name = job.repo().name}));
        });
}

ExecPlanResult
plan_exec(const std::string &custom_command, const std::vector<Tree> &config) {
    if (custom_command.find_first_not_of(BLANKS) == std::string::npos) {
        return {.items = {}, .error = "Command must not be empty"};
    }
    const std::string command = reference_placeholders(custom_command);
    std::vector<ExecPlanItem> items;
    for (const auto &tree : config) {
        for (const auto &repo : tree.repos) {
            items.push_back(
                ExecPlanItem{
                    .root = tree.root,
                    .root_path = tree.path,
                    .repo_name = repo.name,
                    .repo_path = construct_repo_path(tree.path, repo.name),
                    .command = command,
                });
        }
    }
    return {.items = items, .error = ""};
}
