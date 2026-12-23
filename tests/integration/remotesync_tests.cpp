#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <functional>
#include <git2.h>
#include <gtest/gtest.h>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using test_utils::commit_files;
using test_utils::contains;
using test_utils::read_file;
using test_utils::snapshot_repo;
using test_utils::write_file;

const GitGuard git_guard;

struct RemoteSyncTests : public ::testing::Test {
    test_utils::TempDir temp{"mrm-remotesync"};
    const fs::path upstream = temp.path() / "upstream";
    const fs::path fork = temp.path() / "fork.git";
    const fs::path app = temp.path() / "work" / "app";

    RemoteSyncTests() {
        test_utils::create_repo(upstream, {{"file.txt", "base\n"}});
        test_utils::create_branch(upstream.string(), "feature");
        GitManager::clone(upstream.string(), app.string());

        git_repository *bare = nullptr;
        EXPECT_EQ(0, git_repository_init(&bare, fork.string().c_str(), 1));
        git_repository_free(bare);
        GitManager::add_remote(
            app.string(),
            Remote{.name = "upstream", .url = upstream.string()});
        set_url("origin", fork);
        publish_local_master();

        commit_files(app, {{"file.txt", "local\n"}});
        write_file(app / "file.txt", "edited\n");
        write_file(app / "untracked.txt", "untracked\n");
    }

    void set_url(const std::string &remote, const fs::path &url) const {
        GitManager::set_remote_url(
            app.string(),
            Remote{.name = remote, .url = url.string()});
    }

    void publish_local_master() const {
        GitManager::push(app.string(), "origin", "master", "master");
    }

    void advance_upstream() const {
        commit_files(upstream, {{"file.txt", "incoming\n"}});
    }

    void leave_stale_ref(const std::string &branch) const {
        const fs::path refs = app / ".git/refs/remotes/upstream";
        fs::create_directories(refs);
        write_file(refs / branch, tip(upstream / ".git", "master"));
    }

    [[nodiscard]] test_utils::CliResult
    sync(std::vector<std::string> options) const {
        std::vector<std::string> args{
            "mrm",
            "remotesync",
            "--find",
            app.parent_path().string(),
            "--source",
            "upstream",
            "--target",
            "origin",
        };
        args.insert(args.end(), options.begin(), options.end());
        return test_utils::run_cli(args);
    }

    [[nodiscard]] static std::string
    tip(const fs::path &git_dir, const std::string &branch) {
        return read_file(git_dir / "refs/heads" / branch);
    }
};

struct SyncCase {
    std::string name;
    std::string branch;
    std::function<void(const RemoteSyncTests &)> arrange;
    int exit_code;
    std::string message;
    std::string pushed_from;
};

void PrintTo(const SyncCase &sync_case, std::ostream *out) {
    *out << sync_case.name;
}

class RemoteSyncCaseTests : public RemoteSyncTests,
                            public ::testing::WithParamInterface<SyncCase> {};

TEST_P(RemoteSyncCaseTests, MovesOnlyTheTargetBranch) {
    const auto &[name, branch, arrange, exit_code, message, pushed_from] =
        GetParam();
    arrange(*this);
    const auto local = snapshot_repo(app);
    const std::string target = tip(fork, branch);

    const auto dry_run = sync({"--branch", branch, "--dry-run"});
    EXPECT_EQ(exit_code, dry_run.exit_code);
    EXPECT_TRUE(contains(
        dry_run.output,
        pushed_from.empty() ? message : "DRY-RUN would push " + pushed_from))
        << dry_run.output;
    EXPECT_EQ(target, tip(fork, branch));
    EXPECT_EQ(local, snapshot_repo(app));

    const auto result = sync({"--branch", branch});
    EXPECT_EQ(exit_code, result.exit_code);
    EXPECT_TRUE(contains(result.output, message)) << result.output;
    EXPECT_EQ(
        pushed_from.empty()
            ? target
            : tip((pushed_from.starts_with("local") ? app : upstream) / ".git",
                  branch),
        tip(fork, branch));
    EXPECT_EQ(local, snapshot_repo(app));
}

INSTANTIATE_TEST_SUITE_P(
    RemoteSync,
    RemoteSyncCaseTests,
    ::testing::Values(
        SyncCase{
            "SourceAhead",
            "master",
            [](const auto &repos) { repos.advance_upstream(); },
            0,
            "[master] Synced",
            "upstream/master to origin/master"},
        SyncCase{
            "UpToDate",
            "master",
            [](const auto &) {},
            0,
            "[master] Already up-to-date",
            ""},
        SyncCase{
            "TargetMissing",
            "feature",
            [](const auto &) {},
            0,
            "[feature] Synced",
            "upstream/feature to origin/feature"},
        SyncCase{
            "SourceMissing",
            "topic",
            [](const auto &repos) {
                test_utils::create_branch(repos.app.string(), "topic");
                repos.leave_stale_ref("topic");
            },
            0,
            "[topic] Synced",
            "local topic to origin/topic"},
        SyncCase{
            "SourceMissingEverywhere",
            "topic",
            [](const auto &repos) { repos.leave_stale_ref("topic"); },
            0,
            "[topic] Missing source branch, skipped",
            ""},
        SyncCase{
            "SourceUnreachable",
            "master",
            [](const auto &repos) {
                repos.set_url("upstream", repos.temp.path() / "missing");
            },
            1,
            "[master] Failed to fetch remote",
            ""},
        SyncCase{
            "TargetUnreachable",
            "master",
            [](const auto &repos) {
                repos.advance_upstream();
                repos.set_url("origin", repos.temp.path() / "missing");
            },
            1,
            "[master] Failed to fetch remote",
            ""},
        SyncCase{
            "TargetAhead",
            "master",
            [](const auto &repos) { repos.publish_local_master(); },
            1,
            "[master] Target is ahead",
            ""},
        SyncCase{
            "Diverged",
            "master",
            [](const auto &repos) {
                repos.publish_local_master();
                repos.advance_upstream();
            },
            1,
            "[master] Branches diverged",
            ""}),
    [](const auto &info) { return info.param.name; });

TEST_F(RemoteSyncTests, PushRefusedByTheTargetFails) {
    advance_upstream();
    const std::string target = tip(fork, "master");
    write_file(fork / "refs/heads/master.lock", "");
    const auto [exit_code, output] = sync({"--branch", "master"});
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "[master] Failed to push")) << output;
    EXPECT_EQ(target, tip(fork, "master"));
}

TEST_F(RemoteSyncTests, PushNeverForces) {
    const std::string behind =
        read_file(app / ".git/refs/remotes/origin/master");
    publish_local_master();
    const std::string target = tip(fork, "master");
    ASSERT_NE(target, behind);
    advance_upstream();
    const std::string diverged =
        GitManager::fetch_branch(app.string(), "upstream", "master")
            .value_or("missing");

    for (const std::string &source :
         {behind.substr(0, diverged.size()), diverged}) {
        try {
            GitManager::push(app.string(), "origin", source, "master");
            ADD_FAILURE() << "pushed";
        } catch (const std::runtime_error &e) {
            EXPECT_TRUE(contains(e.what(), "non-fastforward")) << e.what();
        }
        EXPECT_EQ(target, tip(fork, "master"));
    }
}

TEST_F(RemoteSyncTests, RepoStaysFailedWhenALaterBranchSucceeds) {
    publish_local_master();
    const auto [exit_code, output] =
        sync({"--branch", "master", "--branch", "feature"});
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(
        contains(output, "[FAILED] " + app.parent_path().string() + "/app\n"))
        << output;
    EXPECT_TRUE(contains(output, "[master] Target is ahead")) << output;
    EXPECT_TRUE(contains(output, "[feature] Synced")) << output;
}
