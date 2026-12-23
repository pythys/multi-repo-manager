#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <exception>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using test_utils::cli_error;
using test_utils::contains;
using test_utils::create_repo;
using test_utils::run_cli;

const GitGuard git_guard;
const std::string ALREADY_DECLARED = "Already declared as `work/app`";

std::vector<std::string> with_options(
    std::vector<std::string> args,
    const std::vector<std::string> &options) {
    args.insert(args.end(), options.begin(), options.end());
    return args;
}

class DuplicateDirectoryTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("origin");
        GitManager::clone("origin", "work/app");
        GitManager::clone("origin", "work/tool");
        fs::create_directory_symlink("work", "alias");
        test_utils::install_scenario("duplicates", "symlinked_root.yml");
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-duplicates"};
};

class DuplicateDirectoryCommands
    : public DuplicateDirectoryTests,
      public testing::WithParamInterface<std::vector<std::string>> {
  protected:
    static std::vector<std::string>
    command(const std::vector<std::string> &options = {}) {
        return with_options(
            with_options(GetParam(), {"--config", "symlinked_root.yml"}),
            options);
    }
};

class DuplicatesInRepoRuns : public DuplicateDirectoryCommands {};
class DuplicatesInOverviews : public DuplicateDirectoryCommands {};

class OverlappingPathsTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("r/app");
        create_repo("other");
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-overlapping-paths"};
};

std::string names(const std::vector<std::string> &options) {
    const auto [exit_code, output] = run_cli(with_options(
        {"mrm", "exec", "--quiet", "--jobs", "1", "--command", "echo {name}"},
        options));
    EXPECT_EQ(0, exit_code);
    return output;
}

std::string save_and_diff(
    const std::vector<std::string> &paths,
    const std::vector<std::string> &depth = {}) {
    const auto args = with_options({"mrm", "find"}, paths);
    EXPECT_EQ(
        0,
        run_cli(with_options(with_options(args, {"--save"}), depth)).exit_code);
    const auto [exit_code, output] =
        run_cli(with_options({"mrm", "diff"}, depth));
    EXPECT_EQ(0, exit_code);
    return output;
}
} // namespace

TEST_P(DuplicatesInRepoRuns, OnlyTheFirstDeclarationIsHandled) {
    const auto [exit_code, output] = run_cli(command());
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "[SUCCEEDED] work/app\n")) << output;
    EXPECT_TRUE(
        contains(output, "[FAILED] alias/app\n  - " + ALREADY_DECLARED + "\n"))
        << output;
    EXPECT_TRUE(contains(output, "[SUCCEEDED] alias/tool\n")) << output;
}

TEST_P(DuplicatesInRepoRuns, FiltersDecideWhichDeclarationsCanFail) {
    const auto [exit_code, output] = run_cli(command({"--root", "alias"}));
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, ALREADY_DECLARED)) << output;

    EXPECT_EQ(0, run_cli(command({"--root", "work"})).exit_code);
    EXPECT_EQ(0, run_cli(command({"--name", "tool"})).exit_code);
}

INSTANTIATE_TEST_SUITE_P(
    Commands,
    DuplicatesInRepoRuns,
    testing::Values(
        std::vector<std::string>{"mrm", "update"},
        std::vector<std::string>{"mrm", "status"},
        std::vector<std::string>{
            "mrm",
            "remotesync",
            "--source",
            "origin",
            "--target",
            "origin",
            "--branch",
            "master",
        },
        std::vector<std::string>{"mrm", "exec", "--command", "echo ran"}),
    [](const auto &command) { return command.param.at(1); });

TEST_P(DuplicatesInOverviews, NothingIsPrintedButTheError) {
    test_utils::StdoutCapture capture;
    try {
        test_utils::call_cli(command());
        ADD_FAILURE() << "No error";
    } catch (const std::exception &e) {
        EXPECT_EQ("alias/app: " + ALREADY_DECLARED, e.what());
    }
    EXPECT_EQ("", capture.finish());
}

INSTANTIATE_TEST_SUITE_P(
    Commands,
    DuplicatesInOverviews,
    testing::Values(
        std::vector<std::string>{"mrm", "list"},
        std::vector<std::string>{"mrm", "list", "--summary"},
        std::vector<std::string>{"mrm", "diff"}));

TEST_F(DuplicateDirectoryTests, ListOnlyFailsForDeclarationsTheFiltersKeep) {
    const std::vector<std::string> list = {
        "mrm",
        "list",
        "--config",
        "symlinked_root.yml",
    };
    EXPECT_EQ(0, run_cli(with_options(list, {"--root", "work"})).exit_code);
    EXPECT_EQ(0, run_cli(with_options(list, {"--name", "tool"})).exit_code);
    EXPECT_NE("", cli_error(with_options(list, {"--root", "alias"})));
}

TEST_F(DuplicateDirectoryTests, ExecRunsOncePerDirectory) {
    run_cli({
        "mrm",
        "exec",
        "--config",
        "symlinked_root.yml",
        "--command",
        "echo ran >>log",
    });
    EXPECT_EQ("ran\n", test_utils::read_file("work/app/log"));
}

TEST_F(DuplicateDirectoryTests, SyncChecksTreesExcludedByRoot) {
    const auto [exit_code, output] =
        test_utils::sync("crossed_trees.yml", {"--root", "alias", "--dry-run"});
    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "alias/app\n"
        "  error: " +
            ALREADY_DECLARED + "\nNothing would change\n",
        output);
}

TEST_F(DuplicateDirectoryTests, AnUnresolvablePathFailsOnItsOwn) {
    fs::remove("alias");
    fs::create_directory_symlink("alias", "alias");
    const auto [exit_code, output] = run_cli({
        "mrm",
        "status",
        "--config",
        "symlinked_root.yml",
    });
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "[SUCCEEDED] work/app\n")) << output;
    EXPECT_TRUE(contains(output, "[FAILED] alias/app\n")) << output;
}

TEST_F(OverlappingPathsTests, SavedConfigMatchesTheDisk) {
    create_repo("r/app/lib");
    EXPECT_EQ("", save_and_diff({".", "r"}));
    EXPECT_EQ("other\napp\napp/lib\n", names({"--config", "mrm.yml"}));

    const auto [exit_code, output] = run_cli({"mrm", "sync", "--dry-run"});
    EXPECT_EQ(0, exit_code) << output;
    EXPECT_EQ("Nothing would change\n", output);
}

TEST_F(OverlappingPathsTests, OnePathSpelledTwiceIsOneTree) {
    const std::string expected = run_cli({"mrm", "find", "r"}).output;
    fs::create_directory_symlink("r", "alias");
    EXPECT_EQ(expected, run_cli({"mrm", "find", "r", "./r/"}).output);
    EXPECT_EQ(expected, run_cli({"mrm", "find", "r", "alias"}).output);
    EXPECT_EQ(
        expected,
        run_cli({"mrm", "find", "r", fs::absolute("r").string()}).output);
    EXPECT_EQ("app\n", names({"--find", "r", "alias"}));
}

TEST_F(OverlappingPathsTests, TheDeepestPathListsADirectoryInAnyOrder) {
    fs::create_directories("r/deep");
    create_repo("r/deep/tool");
    fs::create_directory_symlink("r/deep", "alias");
    EXPECT_EQ("other\napp\ntool\n", names({"--find", ".", "r", "r/deep"}));
    EXPECT_EQ("tool\napp\nother\n", names({"--find", "alias", "r", "."}));
}

TEST_F(OverlappingPathsTests, DepthOptionsNeverHideADirectoryFoundInRange) {
    create_repo("r");
    EXPECT_EQ("other\n.\napp\n", names({"--find", ".", "r"}));
    EXPECT_EQ(
        "other\nr\napp\n",
        names({"--find", ".", "r", "--mindepth", "1"}));
    EXPECT_EQ("", save_and_diff({".", "r"}, {"--mindepth", "1"}));
}
