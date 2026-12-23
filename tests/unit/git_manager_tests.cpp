#include "test_utils.hpp"
#include "util/cancellation.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <functional>
#include <gtest/gtest.h>
#include <map>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using test_utils::append_to_config;
using test_utils::commit_files;
using test_utils::create_repo;
using test_utils::read_file;
using test_utils::TempDir;
using test_utils::write_file;

const GitGuard git_guard;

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
    test_utils::create_branch(repo.string(), "feature");
    EXPECT_TRUE(GitManager::branch_exists(repo.string(), "feature"));
}

TEST(GitManagerLocalTests, CreateBranchIsCheckoutableViaClone) {
    TempDir temp;
    const fs::path repo = temp.path() / "src";
    create_repo(repo, {{"file.txt", "hello\n"}});
    test_utils::create_branch(repo.string(), "feature");

    const fs::path clone = temp.path() / "clone";
    GitManager::clone(repo.string(), clone.string(), 0, "feature");
    EXPECT_TRUE(fs::exists(clone / "file.txt"));
}

TEST(GitManagerLocalTests, GetBranchesReturnsDeterministicSortedOrder) {
    TempDir temp;
    const fs::path source = temp.path() / "source";
    create_repo(source, {{"file.txt", "hello\n"}});
    test_utils::create_branch(source.string(), "agentic");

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
    test_utils::create_branch(repo, "same-commit");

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

TEST(GitManagerLocalTests, GetRemotesReturnsUrlsAsConfigured) {
    TempDir temp;
    const std::string repo = (temp.path() / "src").string();
    GitManager::init(repo, "master");
    GitManager::add_remote(repo, Remote{.name = "origin", .url = "short:app"});
    append_to_config(
        repo,
        "[remote \"mirror\"]\n\tpushurl = short:mirror\n"
        "[url \"https://token@example.com/\"]\n\tinsteadOf = short:\n");

    const std::vector<Remote> remotes = GitManager::get_remotes(repo);
    ASSERT_EQ(2, remotes.size());
    EXPECT_EQ("mirror", remotes[0].name);
    EXPECT_EQ("", remotes[0].url);
    EXPECT_EQ("origin", remotes[1].name);
    EXPECT_EQ("short:app", remotes[1].url);
}

TEST(GitManagerLocalTests, UnreadableFilesAreNotTakenForMissingOnes) {
    TempDir temp;
    const std::string repo = (temp.path() / "src").string();
    create_repo(repo);
    const fs::path alternates =
        temp.path() / "src/.git/objects/info/alternates";
    fs::create_directories(alternates.parent_path());
    write_file(alternates, "../../../lender/.git/objects\n");
    const test_utils::RestrictedPath config(
        temp.path() / "src/.git/config",
        fs::perms::none);
    const test_utils::RestrictedPath lender(alternates, fs::perms::none);
    if (!config.effective()) {
        GTEST_SKIP() << "Permissions are not enforced";
    }

    EXPECT_THROW(GitManager::get_remotes(repo), std::runtime_error);
    EXPECT_THROW(GitManager::get_history_paths(repo), std::runtime_error);
}

TEST(GitManagerLocalTests, OnlyADirectoryWithoutGitMetadataIsNotARepo) {
    TempDir temp;
    const auto is_repo = [&](const std::string &name) {
        return GitManager::is_repo((temp.path() / name).string());
    };
    create_repo(temp.path() / "repo");
    fs::create_directories(temp.path() / "empty/.git");
    write_file(temp.path() / "file", "");
    EXPECT_TRUE(is_repo("repo"));
    for (const char *name : {"missing/deep", "empty", "file", "file/below"}) {
        EXPECT_FALSE(is_repo(name)) << name;
    }

    create_repo(temp.path() / "corrupt");
    append_to_config(temp.path() / "corrupt", "[broken\n");
    fs::create_directories(temp.path() / "unrecognised/.git/objects");
    fs::create_directories(temp.path() / "bare/objects");
    fs::create_directory(temp.path() / "bare/refs");
    fs::create_directory(temp.path() / "unlinked");
    write_file(temp.path() / "unlinked/.git", "gitdir: ../missing\n");
    fs::create_directory_symlink("missing", temp.path() / "unmounted");
    for (const auto &[name, reason] : std::map<std::string, std::string>{
             {"corrupt", "failed to parse config file"},
             {"bare", "could not find repository"},
             {"unrecognised", "could not find repository"},
             {"unlinked", "failed to resolve path"},
             {"unmounted", "failed to resolve path"},
             {"unmounted/app", "failed to resolve path"},
         }) {
        try {
            is_repo(name);
            ADD_FAILURE() << name;
        } catch (const std::runtime_error &e) {
            EXPECT_TRUE(test_utils::contains(e.what(), reason)) << e.what();
        }
    }
}

TEST(GitManagerLocalTests, ACancelledRunTransfersNothing) {
    const TempDir temp;
    const std::string origin = (temp.path() / "origin").string();
    const std::string repo = (temp.path() / "repo").string();
    const std::string clone = (temp.path() / "clone").string();
    create_repo(origin);
    GitManager::clone(origin, repo);
    commit_files(origin, {{"new.txt", "new\n"}});
    const auto before = test_utils::snapshot_repo(repo);

    const test_utils::CancelledRun cancelled;
    EXPECT_THROW(GitManager::clone(origin, clone), Cancelled);
    EXPECT_THROW(GitManager::fetch_branch(repo, "origin", "master"), Cancelled);
    EXPECT_THROW(GitManager::fast_forward(repo), Cancelled);
    EXPECT_THROW(
        GitManager::push(repo, "origin", "refs/heads/master", "new"),
        Cancelled);

    EXPECT_FALSE(fs::exists(clone));
    EXPECT_EQ(before, test_utils::snapshot_repo(repo));
    EXPECT_FALSE(GitManager::branch_exists(origin, "new"));
}

TEST(GitManagerLocalTests, FetchBranchReportsWhatTheRemoteAdvertises) {
    TempDir temp;
    const std::string source = (temp.path() / "source").string();
    const std::string rewritten = (temp.path() / "rewritten").string();
    const std::string clone = (temp.path() / "clone").string();
    for (const auto &repo : {source, rewritten}) {
        create_repo(repo, {{"file.txt", repo}});
    }
    test_utils::create_branch(source, "feature");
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
    test_utils::commit(source, "move master past feature");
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
        test_utils::create_branch(app.string(), "master");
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
    test_utils::commit(app.string(), "add submodule");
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
