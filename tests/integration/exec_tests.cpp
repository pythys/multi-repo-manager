#include "command/exec.hpp"
#include "test_utils.hpp"
#include <filesystem>
#include <gtest/gtest.h>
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
                        .children = {},
                        .messages = {},
                    },
                    Repo{
                        .name = "repo2",
                        .remotes = {},
                        .branches = {},
                        .children = {},
                        .messages = {},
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
                        .children = {},
                        .messages = {},
                    },
                },
            .path = "/tree-b",
        },
    };
}
} // namespace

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
        plan_exec("find {path} -name '*.cpp'", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_FALSE(plan.items.empty());
    EXPECT_EQ(
        std::string("find /tree-a/repo1 -name '*.cpp'"),
        plan.items[0].command);
}

TEST(ExecTests, InvalidCommandSyntaxReturnsPlanError) {
    const ExecPlanResult plan =
        plan_exec("git rev-parse \"oops", sample_config());
    EXPECT_FALSE(plan.error.empty());
    EXPECT_TRUE(plan.items.empty());
}

TEST(ExecTests, UnterminatedSingleQuoteReturnsPlanError) {
    const ExecPlanResult plan = plan_exec("echo 'oops", sample_config());
    EXPECT_FALSE(plan.error.empty());
    EXPECT_TRUE(plan.items.empty());
}

TEST(ExecTests, TrailingEscapeReturnsPlanError) {
    const ExecPlanResult plan = plan_exec("echo foo\\", sample_config());
    EXPECT_FALSE(plan.error.empty());
    EXPECT_TRUE(plan.items.empty());
}

TEST(ExecTests, PlaceholderPathSubstitution) {
    const ExecPlanResult plan = plan_exec("echo {path}", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(std::string("echo /tree-a/repo1"), plan.items[0].command);
    EXPECT_EQ(std::string("echo /tree-a/repo2"), plan.items[1].command);
    EXPECT_EQ(std::string("echo /tree-b/repo3"), plan.items[2].command);
}

TEST(ExecTests, PlaceholderNameSubstitution) {
    const ExecPlanResult plan = plan_exec("echo {name}", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(std::string("echo repo1"), plan.items[0].command);
    EXPECT_EQ(std::string("echo repo2"), plan.items[1].command);
    EXPECT_EQ(std::string("echo repo3"), plan.items[2].command);
}

TEST(ExecTests, PlaceholderRootSubstitution) {
    const ExecPlanResult plan = plan_exec("echo {root}", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(std::string("echo /tree-a"), plan.items[0].command);
    EXPECT_EQ(std::string("echo /tree-a"), plan.items[1].command);
    EXPECT_EQ(std::string("echo /tree-b"), plan.items[2].command);
}

TEST(ExecTests, MultiplePlaceholdersInSameCommand) {
    const ExecPlanResult plan =
        plan_exec("echo {name} at {path}", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(
        std::string("echo repo1 at /tree-a/repo1"),
        plan.items[0].command);
}

TEST(ExecTests, PlaceholderInMiddleOfArgument) {
    const ExecPlanResult plan =
        plan_exec("tar -czf /backup/{name}.tar.gz {path}", sample_config());

    ASSERT_TRUE(plan.error.empty());
    ASSERT_EQ(3, plan.items.size());
    EXPECT_EQ(
        std::string("tar -czf /backup/repo1.tar.gz /tree-a/repo1"),
        plan.items[0].command);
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
