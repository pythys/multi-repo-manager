#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <filesystem>
#include <git2.h>
#include <gtest/gtest.h>
#include <string>

namespace {
namespace fs = std::filesystem;
using test_utils::stage;
using test_utils::write_file;

const GitGuard git_guard;

void merge(const std::string &path, const std::string &branch) {
    git_repository *repo = nullptr;
    git_annotated_commit *head = nullptr;
    EXPECT_EQ(0, git_repository_open(&repo, path.c_str()));
    EXPECT_EQ(
        0,
        git_annotated_commit_from_revspec(&head, repo, branch.c_str()));
    const git_annotated_commit *heads = head;
    EXPECT_EQ(0, git_merge(repo, &heads, 1, nullptr, nullptr));
    git_annotated_commit_free(head);
    git_repository_free(repo);
}

test_utils::CliResult status(const std::string &option) {
    return test_utils::run_cli({"mrm", "status", option, "--find", "work"});
}
} // namespace

TEST(StatusTests, RootPassedTwiceIsReportedOnce) {
    const test_utils::ScopedTempCwd scratch("mrm-status-same-root");
    test_utils::create_repo("work/app");

    const auto [exit_code, output] =
        test_utils::run_cli({"mrm", "status", "--find", "work", "./work/"});

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[SUCCEEDED] work/app\n"
        "  - Collecting status\n"
        "  - No changes detected\n"
        "  - Status collected\n",
        output);
}

TEST(StatusTests, OnlyReposShownByModifiedAreAnnounced) {
    const test_utils::ScopedTempCwd scratch("mrm-status-progress");
    test_utils::create_repo("work/clean", {{"file", "one"}});
    test_utils::create_repo("work/edited", {{"file", "one"}});
    write_file("work/edited/file", "two");

    test_utils::StderrCapture progress;
    const auto [exit_code, output] = status("--modified");

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("[SUCCEEDED] work/edited\n", progress.finish());
    EXPECT_TRUE(output.starts_with("mrm report\n\nwork\n")) << output;
    EXPECT_TRUE(test_utils::contains(output, "[SUCCEEDED] work/edited\n"));
    EXPECT_FALSE(test_utils::contains(output, "work/clean"));
}

TEST(StatusTests, EveryKindOfChangeHasItsLabel) {
    const test_utils::ScopedTempCwd scratch("mrm-status-labels");
    const fs::path app = "work/app";
    test_utils::create_repo(
        app,
        {
            {"deleted", "deleted\n"},
            {"modified", "modified\n"},
            {"renamed", "renamed\n"},
            {"staged/deleted", "staged deleted\n"},
            {"staged/modified", "staged modified\n"},
            {"staged/renamed", "staged renamed\n"},
            {"staged/typechanged", "staged typechanged\n"},
            {"typechanged", "typechanged\n"},
        });
    const auto change = [&](const fs::path &directory) {
        write_file(directory / "new", directory.string() + " new\n");
        write_file(directory / "modified", "edited\n");
        fs::remove(directory / "deleted");
        fs::rename(directory / "renamed", directory / "renamed-to");
        fs::remove(directory / "typechanged");
        fs::create_symlink("modified", directory / "typechanged");
    };
    change(app / "staged");
    for (const char *name : {
             "new",
             "modified",
             "deleted",
             "renamed",
             "renamed-to",
             "typechanged",
         }) {
        stage(app, "staged/" + std::string(name));
    }
    change(app);

    const auto [exit_code, output] = status("--quiet");

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ(
        "Deleted file: deleted\n"
        "Modified file: modified\n"
        "New file: new\n"
        "Renamed file: renamed-to\n"
        "Deleted file staged: staged/deleted\n"
        "Modified file staged: staged/modified\n"
        "New file staged: staged/new\n"
        "Renamed file staged: staged/renamed-to\n"
        "Type-changed file staged: staged/typechanged\n"
        "Type-changed file: typechanged\n",
        output);
}

TEST(StatusTests, ConflictedFilesHaveTheirLabel) {
    const test_utils::ScopedTempCwd scratch("mrm-status-conflict");
    const std::string app = "work/app";
    test_utils::create_repo(app, {{"file", "base\n"}});
    test_utils::create_branch(app, "dev");
    test_utils::commit_files(app, {{"file", "master\n"}});
    GitManager::switch_branch(app, "dev");
    test_utils::commit_files(app, {{"file", "dev\n"}});
    merge(app, "master");

    const auto [exit_code, output] = status("--quiet");

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("Conflicted file: file\n", output);
}

TEST(StatusTests, AMissingRepoFailsAndTheOthersAreReported) {
    const test_utils::ScopedTempCwd scratch("mrm-status-missing");
    test_utils::create_repo("first/app");
    test_utils::create_repo("second/tool", {{"file", "one"}});
    write_file("second/tool/file", "two");
    const std::string config =
        test_utils::install_scenario("sync", "multiple_trees.yml");

    const auto [exit_code, output] =
        test_utils::run_cli({"mrm", "status", "--modified", "-c", config});

    EXPECT_EQ(1, exit_code);
    EXPECT_FALSE(test_utils::contains(output, "first/app")) << output;
    EXPECT_TRUE(
        test_utils::contains(
            output,
            "[FAILED] second/lib\n"
            "  - Collecting status\n"
            "  - Failed to open repository in "))
        << output;
    EXPECT_TRUE(
        test_utils::contains(
            output,
            "[SUCCEEDED] second/tool\n"
            "  - Collecting status\n"
            "  - Modified file: file\n"))
        << output;
}
