#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <functional>
#include <git2.h>
#include <gtest/gtest.h>
#include <map>
#include <ostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using test_utils::commit_files;
using test_utils::create_repo;
using test_utils::read_file;
using test_utils::write_file;

const GitGuard git_guard;

int sync_and_update(
    const std::string &scenario,
    const std::vector<std::string> &options) {
    EXPECT_EQ(0, test_utils::sync(scenario).exit_code);
    std::vector<std::string> args = {"mrm", "update", "--config", scenario};
    args.insert(args.end(), options.begin(), options.end());
    return test_utils::run_cli(args).exit_code;
}

TEST(UpdateTests, DefaultTimeoutIsApplied) {
    const test_utils::ScopedTempCwd scratch("mrm-update-default-timeout");
    EXPECT_EQ(0, sync_and_update("basic_repositories.yml", {}));
}

TEST(UpdateTests, CustomTimeoutWorksWithMultipleRepos) {
    const test_utils::ScopedTempCwd scratch("mrm-update-custom-timeout");
    EXPECT_EQ(
        0,
        sync_and_update(
            "multiple_trees.yml",
            {"--jobs", "2", "--timeout", "180"}));
}

void stage(const fs::path &path, const std::string &file) {
    git_repository *repo = nullptr;
    git_index *index = nullptr;
    EXPECT_EQ(0, git_repository_open(&repo, path.string().c_str()));
    EXPECT_EQ(0, git_repository_index(&index, repo));
    EXPECT_EQ(0, git_index_add_bypath(index, file.c_str()));
    EXPECT_EQ(0, git_index_write(index));
    git_index_free(index);
    git_repository_free(repo);
}

struct FastForwardTests : public ::testing::Test {
    test_utils::TempDir temp{"mrm-fast-forward"};
    const fs::path origin = temp.path() / "origin";
    const fs::path app = temp.path() / "work" / "app";

    FastForwardTests() {
        create_repo(
            origin,
            {
                {"tracked.txt", "base\n"},
                {"staged.txt", "base\n"},
                {"edited.txt", "base\n"},
                {"deleted.txt", "base\n"},
                {"old/removed.txt", "base\n"},
            });
        GitManager::clone(origin.string(), app.string());
    }

    void publish() const {
        fs::remove_all(origin / "old");
        commit_files(
            origin,
            {
                {"tracked.txt", "incoming\n"},
                {"new/added.txt", "incoming\n"},
            });
    }

    [[nodiscard]] test_utils::CliResult update() const {
        return test_utils::run_cli({
            "mrm",
            "update",
            "--find",
            app.parent_path().string(),
            "--name",
            "app",
        });
    }

    [[nodiscard]] std::map<std::string, std::string> snapshot() const {
        return test_utils::snapshot_repo(app);
    }

    [[nodiscard]] static std::string head(const fs::path &repo) {
        return read_file(repo / ".git/refs/heads/master");
    }
};

TEST_F(FastForwardTests, BehindKeepsUnrelatedWork) {
    publish();
    write_file(app / "staged.txt", "staged\n");
    stage(app, "staged.txt");
    write_file(app / "edited.txt", "edited\n");
    fs::remove(app / "deleted.txt");
    write_file(app / "untracked.txt", "untracked\n");
    create_repo(app / "child", {{"nested.txt", "nested\n"}});
    create_repo(app / "old/child", {{"nested.txt", "nested\n"}});
    auto expected = snapshot();
    expected.erase("old/removed.txt");
    expected["tracked.txt"] = expected["new/added.txt"] = "incoming\n";
    expected[".git/refs/heads/master"] = head(origin);

    const auto [result, output] = update();

    EXPECT_EQ(0, result);
    EXPECT_TRUE(test_utils::contains(output, "3 files changed"));
    auto actual = snapshot();
    actual[".git/index"] = expected[".git/index"];
    EXPECT_EQ(expected, actual);
    EXPECT_EQ(
        (std::vector<std::string>{
            "New file: child/",
            "Deleted file: deleted.txt",
            "Modified file: edited.txt",
            "New file: old/",
            "Modified file staged: staged.txt",
            "New file: untracked.txt",
        }),
        GitManager::get_status(app.string()).messages);
}

TEST_F(FastForwardTests, UpToDateAndAheadAreUnchanged) {
    const auto up_to_date = update();
    EXPECT_EQ(0, up_to_date.exit_code);
    EXPECT_TRUE(test_utils::contains(up_to_date.output, "Already up to date"));

    commit_files(app, {{"tracked.txt", "local\n"}});
    const auto before = snapshot();
    const auto ahead = update();
    EXPECT_EQ(0, ahead.exit_code);
    EXPECT_TRUE(
        test_utils::contains(ahead.output, "Ahead of origin/master by 1"));
    EXPECT_EQ(before, snapshot());
}

TEST_F(FastForwardTests, FollowsAnUpstreamWithAnotherName) {
    publish();
    GitManager::create_branch(app.string(), "local");
    GitManager::switch_branch(app.string(), "local");
    write_file(
        app / ".git/config",
        read_file(app / ".git/config") + "[branch \"local\"]\n" +
            "remote = origin\nmerge = refs/heads/master\n");
    EXPECT_EQ(0, update().exit_code);
    EXPECT_EQ(head(origin), read_file(app / ".git/refs/heads/local"));
}

struct Refusal {
    std::string name;
    std::string message;
    std::function<void(const fs::path &)> arrange;
};

void PrintTo(const Refusal &refusal, std::ostream *out) {
    *out << refusal.name;
}

class RefusedUpdateTests : public FastForwardTests,
                           public ::testing::WithParamInterface<Refusal> {};

TEST_P(RefusedUpdateTests, ChangesNothing) {
    publish();
    GetParam().arrange(app);
    const auto before = snapshot();
    const auto [result, output] = update();
    EXPECT_EQ(1, result);
    EXPECT_TRUE(test_utils::contains(output, GetParam().message)) << output;
    EXPECT_EQ(before, snapshot());
}

INSTANTIATE_TEST_SUITE_P(
    Update,
    RefusedUpdateTests,
    ::testing::Values(
        Refusal{
            "Diverged",
            "Diverged from origin/master",
            [](const fs::path &app) {
                commit_files(app, {{"edited.txt", "local\n"}});
            }},
        Refusal{
            "EditedFile",
            "would overwrite local files: tracked.txt",
            [](const fs::path &app) {
                write_file(app / "tracked.txt", "edited\n");
            }},
        Refusal{
            "EditMatchingIncoming",
            "would overwrite local files: tracked.txt",
            [](const fs::path &app) {
                write_file(app / "tracked.txt", "incoming\n");
            }},
        Refusal{
            "DeletedFile",
            "would overwrite local files: tracked.txt",
            [](const fs::path &app) { fs::remove(app / "tracked.txt"); }},
        Refusal{
            "StagedThenRestoredFile",
            "would overwrite local files: tracked.txt",
            [](const fs::path &app) {
                write_file(app / "tracked.txt", "staged\n");
                stage(app, "tracked.txt");
                write_file(app / "tracked.txt", "base\n");
            }},
        Refusal{
            "EditedFileRemovedUpstream",
            "would overwrite local files: old/removed.txt",
            [](const fs::path &app) {
                write_file(app / "old/removed.txt", "edited\n");
            }},
        Refusal{
            "UntrackedFile",
            "would overwrite local files: new/added.txt",
            [](const fs::path &app) {
                fs::create_directory(app / "new");
                write_file(app / "new/added.txt", "untracked\n");
            }},
        Refusal{
            "IgnoredFile",
            "would overwrite local files: new/added.txt",
            [](const fs::path &app) {
                fs::create_directory(app / "new");
                write_file(app / "new/added.txt", "ignored\n");
                write_file(app / ".git/info/exclude", "new/\n");
            }},
        Refusal{
            "UntrackedFileInPlaceOfDirectory",
            "would overwrite local files: new",
            [](const fs::path &app) { write_file(app / "new", "file\n"); }},
        Refusal{
            "NestedRepoInPlaceOfDirectory",
            "would overwrite local files: new",
            [](const fs::path &app) { create_repo(app / "new"); }},
        Refusal{
            "MergeInProgress",
            "operation is in progress",
            [](const fs::path &app) {
                write_file(
                    app / ".git/MERGE_HEAD",
                    read_file(app / ".git/refs/heads/master"));
            }},
        Refusal{
            "LockedIndex",
            "index.lock",
            [](const fs::path &app) {
                write_file(app / ".git/index.lock", "");
            }},
        Refusal{
            "UnreachableRemote",
            "Failed to fetch remote",
            [](const fs::path &app) {
                GitManager::set_remote_url(
                    app.string(),
                    Remote{
                        .name = "origin",
                        .url = (app / "missing").string()});
                write_file(app / "edited.txt", "edited\n");
                write_file(app / "untracked.txt", "untracked\n");
                write_file(
                    app / ".git/MERGE_HEAD",
                    read_file(app / ".git/refs/heads/master"));
            }}),
    [](const auto &info) { return info.param.name; });

TEST_F(FastForwardTests, BranchDeletedOnRemoteFails) {
    GitManager::create_branch(origin.string(), "other");
    GitManager::switch_branch(origin.string(), "other");
    publish();
    GitManager::remove_branch(
        origin.string(),
        Branch{.name = "master", .remote = "", .is_current = false});
    const auto before = snapshot();
    const auto [result, output] = update();
    EXPECT_EQ(1, result);
    EXPECT_TRUE(
        test_utils::contains(output, "Missing remote branch origin/master"));
    EXPECT_EQ(before, snapshot());
}

TEST_F(FastForwardTests, SubmodulesAdvanceAndSurviveRemoval) {
    create_repo(origin / "sub", {{"nested.txt", "nested\n"}});
    stage(origin, "sub");
    GitManager::commit(origin.string(), "add submodule");
    EXPECT_EQ(0, update().exit_code);
    commit_files(origin / "sub", {{"nested.txt", "bump\n"}});
    GitManager::commit(origin.string(), "bump submodule");
    EXPECT_EQ(0, update().exit_code);
    EXPECT_EQ(head(origin), head(app));
    EXPECT_FALSE(GitManager::get_status(app.string()).has_changes);

    GitManager::clone((origin / "sub").string(), (app / "sub").string());
    fs::remove_all(origin / "sub");
    GitManager::commit(origin.string(), "remove submodule");
    EXPECT_EQ(0, update().exit_code);
    EXPECT_EQ(head(origin), head(app));
    EXPECT_TRUE(GitManager::is_repo((app / "sub").string()));
    EXPECT_EQ(
        (std::vector<std::string>{"New file: sub/"}),
        GitManager::get_status(app.string()).messages);
}
