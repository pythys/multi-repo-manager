#include "test_utils.hpp"
#include "util/constants.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <functional>
#include <gtest/gtest.h>
#include <ostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using test_utils::commit_files;
using test_utils::create_repo;
using test_utils::read_file;
using test_utils::TempDir;
using test_utils::write_file;

const GitGuard git_guard;

TEST(GitManagerTimeoutTests, DefaultTimeoutConstantIsCorrect) {
    EXPECT_EQ(300, DEFAULT_TIMEOUT);
}

TEST(GitManagerTimeoutTests, CloneSucceedsAcrossTimeoutSettings) {
    const TempDir temp;
    const fs::path source = temp.path() / "source";
    create_repo(source, {{"file.txt", "hi\n"}});

    for (const int timeout : {0, 120, DEFAULT_TIMEOUT}) {
        const fs::path clone =
            temp.path() / ("clone-" + std::to_string(timeout));
        EXPECT_NO_THROW(
            GitManager::clone(source.string(), clone.string(), timeout));
        EXPECT_TRUE(fs::exists(clone / "file.txt"));
    }
}

TEST(GitManagerLocalTests, CommitProducesCloneableHistory) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    create_repo(repo, {{"file.txt", "hello\n"}});

    EXPECT_FALSE(GitManager::get_status(repo.string()).has_changes);
    EXPECT_TRUE(GitManager::branch_exists(repo.string(), "master"));

    const fs::path clone = temp.path() / "clone";
    GitManager::clone(repo.string(), clone.string());
    EXPECT_TRUE(fs::exists(clone / "file.txt"));
}

TEST(GitManagerLocalTests, CommitSupportsMultipleCommits) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    create_repo(repo, {{"a.txt", "a\n"}});
    commit_files(repo, {{"b.txt", "b\n"}});

    EXPECT_FALSE(GitManager::get_status(repo.string()).has_changes);
}

TEST(GitManagerLocalTests, CreateBranchAtHead) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    create_repo(repo, {{"file.txt", "hello\n"}});

    EXPECT_FALSE(GitManager::branch_exists(repo.string(), "feature"));
    GitManager::create_branch(repo.string(), "feature");
    EXPECT_TRUE(GitManager::branch_exists(repo.string(), "feature"));
}

TEST(GitManagerLocalTests, CreateBranchIsCheckoutableViaClone) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    create_repo(repo, {{"file.txt", "hello\n"}});
    GitManager::create_branch(repo.string(), "feature");

    const fs::path clone = temp.path() / "clone";
    GitManager::clone(
        repo.string(),
        clone.string(),
        DEFAULT_TIMEOUT,
        0,
        "feature");
    EXPECT_TRUE(fs::exists(clone / "file.txt"));
}

TEST(GitManagerLocalTests, GetBranchesReturnsDeterministicSortedOrder) {
    TempDir temp;
    const fs::path source = temp.path() / "source";
    create_repo(source, {{"file.txt", "hello\n"}});
    GitManager::create_branch(source.string(), "agentic");

    const fs::path clone = temp.path() / "clone";
    GitManager::clone(source.string(), clone.string());
    GitManager::add_branch(
        clone.string(),
        Branch{.name = "agentic", .remote = "origin", .is_current = false});

    const std::vector<Branch> branches =
        GitManager::get_branches(clone.string());
    ASSERT_EQ(2, branches.size());
    EXPECT_EQ("agentic", branches[0].name);
    EXPECT_FALSE(branches[0].is_current);
    EXPECT_EQ("master", branches[1].name);
    EXPECT_TRUE(branches[1].is_current);
}

TEST(GitManagerLocalTests, RemoveBranchKeepsOnlyTheCheckedOutBranch) {
    TempDir temp;
    const std::string repo = (temp.path() / "repo").string();
    create_repo(repo);
    GitManager::create_branch(repo, "same-commit");

    const auto branches = GitManager::get_local_branches(repo);
    ASSERT_EQ(2, branches.size());
    EXPECT_EQ("", branches[1].remote);
    for (const auto &branch : branches) {
        GitManager::remove_branch(repo, branch);
    }

    EXPECT_TRUE(GitManager::branch_exists(repo, "master"));
    EXPECT_FALSE(GitManager::branch_exists(repo, "same-commit"));
}

TEST(GitManagerLocalTests, GetRemotesReturnsDeterministicSortedOrder) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    GitManager::init(repo.string(), "master");
    GitManager::add_remote(
        repo.string(),
        Remote{.name = "upstream", .url = "https://example.com/upstream.git"});
    GitManager::add_remote(
        repo.string(),
        Remote{.name = "agentic", .url = "https://example.com/agentic.git"});

    const std::vector<Remote> remotes = GitManager::get_remotes(repo.string());
    ASSERT_EQ(2, remotes.size());
    EXPECT_EQ("agentic", remotes[0].name);
    EXPECT_EQ("upstream", remotes[1].name);
}

TEST(GitManagerLocalTests, FetchBranchReportsWhatTheRemoteAdvertises) {
    TempDir temp;
    const std::string source = (temp.path() / "source").string();
    const std::string rewritten = (temp.path() / "rewritten").string();
    const std::string clone = (temp.path() / "clone").string();
    for (const auto &repo : {source, rewritten}) {
        create_repo(repo, {{"file.txt", repo}});
    }
    GitManager::create_branch(source, "feature");
    GitManager::clone(source, clone);
    const auto tip = [](const std::string &repo) {
        return test_utils::read_file(fs::path(repo) / ".git/refs/heads/master");
    };
    const auto fetch = [&](const std::string &branch) {
        return GitManager::fetch_branch(clone, "origin", branch)
            .value_or("missing");
    };
    const auto set_url = [&](const std::string &url) {
        GitManager::set_remote_url(clone, Remote{.name = "origin", .url = url});
    };

    EXPECT_EQ(tip(source), fetch("feature") + "\n");
    GitManager::commit(source, "move master past feature");
    GitManager::remove_branch(
        source,
        Branch{.name = "feature", .remote = "", .is_current = false});
    EXPECT_EQ("missing", fetch("feature"));

    set_url(rewritten);
    EXPECT_EQ(tip(rewritten), fetch("master") + "\n");
    EXPECT_EQ(
        tip(rewritten),
        test_utils::read_file(
            fs::path(clone) / ".git/refs/remotes/origin/master"));

    set_url((temp.path() / "missing").string());
    EXPECT_THROW(fetch("master"), std::runtime_error);
}

struct SwitchBranchTests : public ::testing::Test {
    TempDir temp{"mrm-switch"};
    const fs::path app = temp.path() / "app";

    SwitchBranchTests() {
        GitManager::init(app.string(), "dev");
        commit_files(app, {{"file.txt", "base\n"}, {"kept.txt", "base\n"}});
        GitManager::create_branch(app.string(), "master");
        commit_files(
            app,
            {{"file.txt", "incoming\n"}, {"new/added.txt", "incoming\n"}});
        GitManager::switch_branch(app.string(), "master");
    }

    void commit_detached() const {
        test_utils::detach_head(app);
        commit_files(app, {{"detached.txt", "detached\n"}});
    }

    void switch_to_dev() const {
        GitManager::switch_branch(app.string(), "dev");
    }
};

struct RefusedSwitch {
    std::string name;
    std::string message;
    std::function<void(const SwitchBranchTests &)> arrange;
};

void PrintTo(const RefusedSwitch &refusal, std::ostream *out) {
    *out << refusal.name;
}

class RefusedSwitchTests : public SwitchBranchTests,
                           public ::testing::WithParamInterface<RefusedSwitch> {
};

TEST_P(RefusedSwitchTests, ChangesNothing) {
    GetParam().arrange(*this);
    const auto before = test_utils::snapshot_repo(app);
    try {
        switch_to_dev();
        ADD_FAILURE() << "switched";
    } catch (const std::runtime_error &e) {
        EXPECT_TRUE(test_utils::contains(e.what(), GetParam().message))
            << e.what();
    }
    EXPECT_EQ(before, test_utils::snapshot_repo(app));
}

INSTANTIATE_TEST_SUITE_P(
    SwitchBranch,
    RefusedSwitchTests,
    ::testing::Values(
        RefusedSwitch{
            "EditedFile",
            "would overwrite local files: file.txt",
            [](const auto &repo) {
                write_file(repo.app / "file.txt", "edited\n");
            }},
        RefusedSwitch{
            "UntrackedFile",
            "would overwrite local files: new/added.txt",
            [](const auto &repo) {
                fs::create_directory(repo.app / "new");
                write_file(repo.app / "new/added.txt", "untracked\n");
            }},
        RefusedSwitch{
            "IgnoredFile",
            "would overwrite local files: new/added.txt",
            [](const auto &repo) {
                write_file(repo.app / ".git/info/exclude", "new/\n");
                fs::create_directory(repo.app / "new");
                write_file(repo.app / "new/added.txt", "ignored\n");
            }},
        RefusedSwitch{
            "IgnoredFileInPlaceOfDirectory",
            "would overwrite local files: new",
            [](const auto &repo) {
                write_file(repo.app / ".git/info/exclude", "new\n");
                write_file(repo.app / "new", "ignored\n");
            }},
        RefusedSwitch{
            "MergeInProgress",
            "operation is in progress",
            [](const auto &repo) {
                write_file(
                    repo.app / ".git/MERGE_HEAD",
                    read_file(repo.app / ".git/refs/heads/dev"));
            }},
        RefusedSwitch{
            "CheckedOutInAnotherWorktree",
            "checked out in another worktree",
            [](const auto &repo) {
                const fs::path worktree = repo.temp.path() / "topic";
                test_utils::add_worktree(repo.app, "topic", worktree);
                repo.switch_to_dev();
                GitManager::switch_branch(worktree.string(), "master");
                GitManager::switch_branch(repo.app.string(), "topic");
                GitManager::switch_branch(worktree.string(), "dev");
            }},
        RefusedSwitch{
            "DetachedCommits",
            "commits that no branch, tag or remote contains",
            [](const auto &repo) { repo.commit_detached(); }}),
    [](const auto &info) { return info.param.name; });

TEST_F(SwitchBranchTests, KeepsUnrelatedWork) {
    write_file(app / "kept.txt", "edited\n");
    write_file(app / "untracked.txt", "untracked\n");
    fs::remove(app / "file.txt");
    switch_to_dev();
    EXPECT_EQ("incoming\n", read_file(app / "file.txt"));
    EXPECT_EQ("incoming\n", read_file(app / "new/added.txt"));
    EXPECT_EQ(
        (std::vector<std::string>{
            "Modified file: kept.txt",
            "New file: untracked.txt",
        }),
        GitManager::get_status(app.string()).messages);
}

TEST_F(SwitchBranchTests, LeavesDetachedCommitsThatAnyRefContains) {
    for (const char *ref : {"heads/kept", "tags/kept", "remotes/origin/kept"}) {
        commit_detached();
        const fs::path path = app / ".git/refs" / ref;
        fs::create_directories(path.parent_path());
        write_file(path, read_file(app / ".git/HEAD"));
        EXPECT_NO_THROW(switch_to_dev()) << ref;
        fs::remove(path);
    }
}

TEST_F(SwitchBranchTests, ReplacesOnlyEmptySubmoduleDirectories) {
    const fs::path lib = app / "lib";
    create_repo(lib);
    GitManager::commit(app.string(), "add submodule");
    fs::rename(lib, temp.path() / "lib");
    fs::create_directory(lib);
    switch_to_dev();
    EXPECT_FALSE(GitManager::get_status(app.string()).has_changes);

    GitManager::switch_branch(app.string(), "master");
    fs::remove(lib);
    fs::rename(temp.path() / "lib", lib);
    switch_to_dev();
    EXPECT_TRUE(GitManager::is_repo(lib.string()));
}

TEST_F(SwitchBranchTests, FillsAnEmptyWorktree) {
    fs::remove(app / ".git/index");
    fs::remove(app / "file.txt");
    fs::remove(app / "kept.txt");
    switch_to_dev();
    EXPECT_FALSE(GitManager::get_status(app.string()).has_changes);
    EXPECT_EQ("base\n", read_file(app / "kept.txt"));
}

TEST(GitManagerNetworkTests, CloneFromGitHubOverHttps) {
    TempDir temp;
    const fs::path clone = temp.path() / "hello";
    EXPECT_NO_THROW(
        GitManager::clone(
            "https://github.com/octocat/Hello-World",
            clone.string()));
    EXPECT_TRUE(fs::exists(clone / "README"));
}
