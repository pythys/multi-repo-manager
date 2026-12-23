#include "command/exec.hpp"
#include "test_utils.hpp"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <vector>

namespace {
std::vector<Tree> sample_config() {
    return {
        Tree{
            .root = "/tree-a",
            .repos =
                {
                    Repo{
                        .name = "repo1",
                        .remotes = {},
                        .branches = {},
                    },
                    Repo{
                        .name = "repo2",
                        .remotes = {},
                        .branches = {},
                    },
                },
            .path = "/tree-a",
        },
        Tree{
            .root = "/tree-b",
            .repos =
                {
                    Repo{
                        .name = "repo3",
                        .remotes = {},
                        .branches = {},
                    },
                },
            .path = "/tree-b",
        },
    };
}

const std::vector<std::string> AWKWARD_NAMES = {
    "my repo",
    "it's",
    "say \"hi\"",
    ";touch INJECTED",
    "$(touch INJECTED)",
};

test_utils::CliResult
exec_in(const std::string &scenario, const std::string &command) {
    return test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--jobs",
        "1",
        "--config",
        test_utils::install_scenario("exec", scenario),
        "--command",
        command,
    });
}

std::string awkward_output(const std::string &command) {
    for (const auto &name : AWKWARD_NAMES) {
        const auto repo = std::filesystem::path("my trees") / name;
        std::filesystem::create_directories(repo);
        test_utils::write_file(repo / "a b.cpp", "");
    }
    const auto [exit_code, output] = exec_in("awkward_names.yml", command);
    EXPECT_EQ(0, exit_code);
    for (const auto &entry :
         std::filesystem::recursive_directory_iterator(".")) {
        EXPECT_NE("INJECTED", entry.path().filename());
    }
    return output;
}

std::string
for_each_awkward_name(const std::string &before, const std::string &after) {
    std::string lines;
    for (const auto &name : AWKWARD_NAMES) {
        lines += before;
        lines += name;
        lines += after;
        lines += '\n';
    }
    return lines;
}

test_utils::CliResult exec_in_repo1(const std::string &command) {
    std::filesystem::create_directories("test_exec_quiet/repo1");
    return exec_in("quiet.yml", command);
}
} // namespace

TEST(ExecTests, PlaceholdersExpandToOneWordInEveryQuotingStyle) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-quoting");
    const std::string root =
        (std::filesystem::canonical(scratch.path()) / "my trees").string();
    const std::string paths = for_each_awkward_name("[" + root + "/", "]");
    const std::string names = for_each_awkward_name("[", "]");

    for (const std::string arguments : {
             R"sh({path})sh",
             R"sh("{path}")sh",
             R"sh('{path}')sh",
             R"sh(\{path})sh",
             R"sh({root}/{name})sh",
             R"sh("$MRM_PATH")sh",
             R"sh("$MRM_ROOT/$MRM_NAME")sh",
             R"sh("$(printf %s {path})")sh",
             R"sh("$(printf %s "{path}")")sh",
             R"sh("$(printf %s '{path}')")sh",
             R"sh("`printf %s {path}`")sh",
             R"sh("${UNSET_BY_TEST:-{path}}")sh",
             R"sh({path} # don't)sh",
         }) {
        EXPECT_EQ(paths, awkward_output("printf '[%s]\\n' " + arguments))
            << arguments;
    }
    EXPECT_EQ(paths, awkward_output("true # don't\nprintf '[%s]\\n' {path}"));
    EXPECT_EQ(
        names,
        awkward_output("name={name}; printf '[%s]\\n' \"${name}\""));
}

TEST(ExecTests, PlaceholdersJoinTheTextAroundThem) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-adjacent");
    const std::string root =
        (std::filesystem::canonical(scratch.path()) / "my trees").string();
    const auto print = [](const std::string &arguments) {
        return awkward_output("printf '[%s]\\n' " + arguments);
    };

    EXPECT_EQ(
        for_each_awkward_name("[" + root + "/", "/a b.cpp]"),
        print("{path}/*.cpp"));
    EXPECT_EQ(
        for_each_awkward_name("[/backup/", ".tar.gz]"),
        print("/backup/{name}.tar.gz"));
    EXPECT_EQ(
        for_each_awkward_name("[", "_suffix]"),
        print(R"sh("{name}_suffix")sh"));
    EXPECT_EQ(
        for_each_awkward_name("[a ", " b]"),
        print(R"sh('a {name} b')sh"));
    EXPECT_EQ(for_each_awkward_name("[\"", "\"]"), print(R"sh(\"{name}\")sh"));
    EXPECT_EQ(for_each_awkward_name("[\\", "]"), print(R"sh("\{name}")sh"));
}

TEST(ExecTests, PlanIncludesMatchingReposWithResolvedPaths) {
    const ExecPlanResult plan = plan_exec("git status -sb", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ("/tree-a/repo1", plan.items[0].repo_path);
    EXPECT_EQ("/tree-a/repo2", plan.items[1].repo_path);
    EXPECT_EQ("/tree-b/repo3", plan.items[2].repo_path);
}

TEST(ExecTests, CommandPreservesStructure) {
    const ExecPlanResult plan =
        plan_exec("git rev-parse --is-inside-work-tree", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_FALSE(plan.items.empty());
    EXPECT_EQ(
        std::string("git rev-parse --is-inside-work-tree"),
        plan.items[0].command);
}

TEST(ExecTests, CommandPreservesQuotedArguments) {
    const ExecPlanResult plan =
        plan_exec("git commit -m \"hello world\"", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_FALSE(plan.items.empty());
    EXPECT_EQ(
        std::string("git commit -m \"hello world\""),
        plan.items[0].command);
}

TEST(ExecTests, CommandPreservesSingleQuotedArguments) {
    const ExecPlanResult plan =
        plan_exec("find . -name '*.cpp'", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_FALSE(plan.items.empty());
    EXPECT_EQ(std::string("find . -name '*.cpp'"), plan.items[0].command);
}

TEST(ExecTests, EmptyOrBlankCommandReturnsPlanError) {
    for (const std::string command : {"", " ", " \t\n"}) {
        const ExecPlanResult plan = plan_exec(command, sample_config());
        EXPECT_FALSE(plan.error.empty());
        EXPECT_TRUE(plan.items.empty());
    }
}

TEST(ExecTests, PlannedCommandNeverContainsTheValues) {
    const ExecPlanResult plan =
        plan_exec("echo {name} '{path}' \"{root}\"", sample_config());

    ASSERT_EQ(3, plan.items.size());
    for (const auto &item : plan.items) {
        EXPECT_FALSE(test_utils::contains(item.command, "repo"));
        EXPECT_FALSE(test_utils::contains(item.command, "tree"));
        EXPECT_FALSE(test_utils::contains(item.command, "{name}"));
        EXPECT_FALSE(test_utils::contains(item.command, "{path}"));
        EXPECT_FALSE(test_utils::contains(item.command, "{root}"));
    }
}

TEST(ExecTests, CommandWithoutPlaceholders) {
    const ExecPlanResult plan = plan_exec("ls -la", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(std::string("ls -la"), plan.items[0].command);
}

TEST(ExecTests, QuietModePrintsOnlyCommandOutput) {
    test_utils::ScopedTempCwd scratch("mrm-exec-quiet");
    std::filesystem::create_directories(
        std::filesystem::path("test_exec_quiet") / "repo1");

    const ExecutionOptions options{
        .selector =
            {
                .config_file =
                    test_utils::install_scenario("exec", "quiet.yml"),
                .find_paths = {},
                .root_patterns = {},
                .name_patterns = {},
                .min_depth = 0,
                .max_depth = UNLIMITED_DEPTH,
            },
        .command = "echo quiet-output",
        .jobs = 1,
        .quiet = true,
    };

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const int result = run_exec(options);
    const std::string output = testing::internal::GetCapturedStdout();
    const std::string diagnostics = testing::internal::GetCapturedStderr();

    EXPECT_EQ(0, result);
    EXPECT_EQ("quiet-output\n", output);
    EXPECT_TRUE(diagnostics.empty());
    EXPECT_EQ(std::string::npos, output.find("mrm report"));
    EXPECT_EQ(std::string::npos, output.find("SUCCEEDED"));
    EXPECT_EQ(std::string::npos, output.find("Executing command"));
}

TEST(ExecTests, RepoInsideAnotherTreeRootIsReportedUnderItsOwnRoot) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-overlapping");
    std::filesystem::create_directories("wc/inner/r");

    const auto [exit_code, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--config",
        test_utils::install_scenario("exec", "empty_outer_tree.yml"),
        "--command",
        "echo {name}",
    });

    EXPECT_EQ(0, exit_code);
    EXPECT_TRUE(
        test_utils::contains(
            output,
            "\nwc\n\nwc/inner\n[SUCCEEDED] wc/inner/r\n"))
        << output;
}

TEST(ExecTests, CommandNeverRunsForARepoMissingFromDisk) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-missing-repo");

    const auto [exit_code, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--config",
        test_utils::install_scenario("exec", "quiet.yml"),
        "--command",
        "git init ran",
    });

    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(
        test_utils::contains(output, "[FAILED] test_exec_quiet/repo1\n"));
    EXPECT_TRUE(
        test_utils::contains(output, "Repository directory not found: "));
    EXPECT_FALSE(std::filesystem::exists("ran"));
}

TEST(ExecTests, FailingCommandReportsItsExitCode) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-failing");
    std::filesystem::create_directories("test_exec_quiet/repo1");

    const auto [exit_code, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--config",
        test_utils::install_scenario("exec", "quiet.yml"),
        "--command",
        "echo before; exit 7",
    });

    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(
        test_utils::contains(output, "[FAILED] test_exec_quiet/repo1\n"));
    EXPECT_TRUE(test_utils::contains(output, "before\n"));
    EXPECT_TRUE(test_utils::contains(output, "Command failed with code 7\n"));
}

TEST(ExecTests, AFailingCommandLeavesTheOtherReposAlone) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-others");
    for (const char *repo : {"first/app", "second/lib", "second/tool"}) {
        std::filesystem::create_directories(repo);
    }
    const std::string config =
        test_utils::install_scenario("sync", "multiple_trees.yml");
    const std::map<std::string, std::string> failures = {
        {"exit 3", "3"},
        {"kill -9 $$", "9"},
    };
    for (const auto &[failure, code] : failures) {
        test_utils::StderrCapture diagnostics;
        const auto [exit_code, output] = test_utils::run_cli({
            "mrm",
            "exec",
            "--quiet",
            "--config",
            config,
            "--command",
            "echo {name}; if test {name} = lib; then " + failure + "; fi",
        });

        EXPECT_EQ(1, exit_code);
        EXPECT_EQ("app\nlib\ntool\n", output);
        EXPECT_EQ(
            "second/lib: Command failed with code " + code + "\n",
            diagnostics.finish());
    }
}

TEST(ExecTests, ShellReportsSyntaxErrors) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-syntax");
    EXPECT_EQ(1, exec_in_repo1("echo 'oops").exit_code);
}

TEST(ExecTests, UnbalancedQuoteInAShellCommentIsAccepted) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-comment");
    const auto [exit_code, output] = exec_in_repo1("echo ok # don't");
    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("ok\n", output);
}

TEST(ExecTests, CommandGetsNoStdin) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-stdin");
    test_utils::write_file("input", "leaked\n");
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    ASSERT_NE(nullptr, std::freopen("input", "r", stdin));

    const auto [exit_code, output] = exec_in_repo1("cat; echo done");

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("done\n", output);
}

TEST(ExecTests, BackgroundProcessDoesNotHoldUpTheJob) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-background");
    const auto start = std::chrono::steady_clock::now();

    const auto [exit_code, output] = exec_in_repo1(
        "(sleep 30 & echo $! >pid); "
        "head -c 300000 /dev/zero | tr '\\0' x; echo; echo started");

    EXPECT_LT(
        std::chrono::steady_clock::now() - start,
        std::chrono::seconds(10));
    EXPECT_EQ(0, exit_code);
    EXPECT_EQ(std::string(300000, 'x') + "\nstarted\n", output);
    EXPECT_EQ(0, exec_in_repo1("kill $(cat pid)").exit_code);
}

TEST(ExecTests, ManyParallelJobsAllFinish) {
    const test_utils::ScopedTempCwd scratch("mrm-exec-parallel");
    constexpr std::size_t MAX_NAME_SIZE = 64;
    std::string expected;
    for (std::string name = "r"; name.size() <= MAX_NAME_SIZE; name += 'r') {
        test_utils::create_repo(scratch.path() / name);
        expected += name + "\n";
    }

    const auto [exit_code, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--jobs",
        "16",
        "--find",
        ".",
        "--command",
        "echo {name}",
    });

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ(expected, output);
}
