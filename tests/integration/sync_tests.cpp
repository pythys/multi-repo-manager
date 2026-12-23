#include "command/sync.hpp"
#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <string>

namespace fs = std::filesystem;
using test_utils::contains;
using test_utils::create_repo;
using test_utils::sync;
const GitGuard git_guard;

class SyncTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("origin");
        test_utils::create_branch("origin", "dev");
    }

    static std::string tip(const std::string &repo, const std::string &branch) {
        return test_utils::read_file(
            fs::path(repo) / ".git/refs/heads" / branch);
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-sync"};
};

TEST_F(SyncTests, ChildrenAreSkippedOnlyWhenNothingIsOnDisk) {
    const std::string app_failed = "[FAILED] work/app\n";
    const std::string leaf_skipped =
        "[FAILED] work/app/lib/leaf\n"
        "  - Skipped: parent `app/lib` could not be cloned\n";

    const auto [exit_code, output] = sync("failed_parent.yml");
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, app_failed));
    EXPECT_TRUE(contains(
        output,
        "[FAILED] work/app/lib\n"
        "  - Skipped: parent `app` could not be cloned\n" +
            leaf_skipped + "[SUCCEEDED] work/other\n"))
        << output;
    EXPECT_FALSE(fs::exists("work/app"));

    GitManager::clone("origin", "work/app/lib");
    const auto retried = sync("failed_parent.yml");
    EXPECT_EQ(1, retried.exit_code);
    EXPECT_TRUE(contains(retried.output, app_failed));
    EXPECT_TRUE(GitManager::is_repo("work/app/lib/leaf"));
}

TEST_F(SyncTests, ParentsAndDuplicatesAreFoundAcrossTrees) {
    fs::create_directory("work");
    fs::create_directory_symlink("work", "alias");

    fs::rename("origin", "offline");
    const auto offline = sync("crossed_trees.yml");
    EXPECT_EQ(1, offline.exit_code);
    EXPECT_TRUE(contains(
        offline.output,
        "[FAILED] work/app/plugins/auth\n"
        "  - Skipped: parent `app` could not be cloned\n"))
        << offline.output;
    EXPECT_FALSE(fs::exists("work/app"));

    fs::rename("offline", "origin");
    const auto [exit_code, output] = sync("crossed_trees.yml");
    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work/app/plugins\n"
        "[SUCCEEDED] work/app/plugins/auth\n"
        "  - Cloning repository\n"
        "  - Repository synced\n"
        "\n"
        "work\n"
        "[SUCCEEDED] work/app\n"
        "  - Cloning repository\n"
        "  - Repository synced\n"
        "\n"
        "alias\n"
        "[FAILED] alias/app\n"
        "  - Already declared as `work/app`\n",
        output);
}

TEST_F(SyncTests, AMissingParentInAnExcludedTreeIsNotFilledByItsChildren) {
    const std::string app_skipped =
        "Skipped: parent `app` could not be cloned\n";
    fs::create_directory("work");
    fs::create_directory_symlink("work", "alias");

    const auto dry = sync("excluded_parent.yml", {"--root", "alias*", "-d"});
    EXPECT_EQ(1, dry.exit_code);
    EXPECT_EQ(
        "alias/app/plugins/auth\n"
        "  error: " +
            app_skipped +
            "alias/app/plugins/auth/vendor\n"
            "  error: Skipped: parent `auth` could not be cloned\n"
            "Nothing would change\n",
        dry.output);

    const auto [exit_code, output] =
        sync("excluded_parent.yml", {"--root", "alias*"});
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(
        contains(output, "[FAILED] alias/app/plugins/auth\n  - " + app_skipped))
        << output;
    EXPECT_FALSE(fs::exists("work/app"));

    EXPECT_EQ(0, sync("excluded_parent.yml", {"--root", "work"}).exit_code);
    EXPECT_EQ(0, sync("excluded_parent.yml", {"--root", "alias*"}).exit_code);
    EXPECT_TRUE(GitManager::is_repo("work/app/plugins/auth/vendor"));

    fs::remove_all("work/app/plugins/auth/vendor");
    fs::remove_all("work/app/.git");
    EXPECT_EQ(0, sync("excluded_parent.yml", {"--root", "alias*"}).exit_code);
    EXPECT_TRUE(GitManager::is_repo("work/app/plugins/auth/vendor"));
}

TEST_F(SyncTests, MissingBranchesComeFromTheRemoteAndOthersNeverMove) {
    GitManager::clone("origin", "work/app");
    test_utils::create_branch("work/app", "dev");
    test_utils::commit("work/app", "unpushed");
    const std::string unpushed = tip("work/app", "master");
    const std::string without_upstream = tip("work/app", "dev");
    GitManager::switch_branch("origin", "dev");
    test_utils::commit("origin", "published");
    const std::string published = tip("origin", "dev");

    ASSERT_EQ(0, sync("branches.yml").exit_code);
    EXPECT_EQ(unpushed, tip("work/app", "master"));
    EXPECT_EQ(without_upstream, tip("work/app", "dev"));
    const auto branches = GitManager::get_branches("work/app");
    ASSERT_EQ(2, branches.size());
    EXPECT_EQ("origin", branches[0].remote);
    EXPECT_TRUE(branches[1].is_current);

    GitManager::remove_branch("work/app", branches[0]);
    ASSERT_EQ(0, sync("branches.yml").exit_code);
    EXPECT_EQ(published, tip("work/app", "dev"));

    GitManager::remove_branch("work/app", branches[0]);
    GitManager::switch_branch("origin", "master");
    GitManager::remove_branch("origin", branches[0]);
    const auto [exit_code, output] = sync("branches.yml");
    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "Missing remote branch origin/dev")) << output;
    EXPECT_FALSE(GitManager::branch_exists("work/app", "dev"));
}

TEST_F(SyncTests, OnlyANewCloneStartsAtItsConfiguredRemote) {
    create_repo("upstream");
    test_utils::commit_files("origin", {{"file.txt", "origin\n"}});
    test_utils::commit_files("upstream", {{"file.txt", "upstream\n"}});
    const auto sync_master = [] {
        EXPECT_EQ(0, sync("fork.yml").exit_code);
        EXPECT_FALSE(GitManager::get_status("work/app").has_changes);
        const auto branches = GitManager::get_branches("work/app");
        EXPECT_EQ(2, branches.size());
        EXPECT_TRUE(branches.at(0).is_current);
        EXPECT_EQ("upstream", branches.at(1).remote);
        return tip("work/app", "master");
    };

    EXPECT_EQ(tip("upstream", "master"), sync_master());
    EXPECT_EQ(tip("origin", "dev"), tip("work/app", "dev"));

    fs::remove_all("work/app");
    GitManager::clone("origin", "work/app");
    EXPECT_EQ(tip("origin", "master"), sync_master());
}

TEST_F(SyncTests, ADirtyWorktreeFailsAndKeepsItsBranchesAndFiles) {
    test_utils::create_branch("origin", "stale");
    GitManager::switch_branch("origin", "dev");
    test_utils::commit_files("origin", {{"file.txt", "dev\n"}});
    GitManager::switch_branch("origin", "master");
    test_utils::commit_files(
        "origin",
        {{"added.txt", "master\n"}, {"file.txt", "master\n"}});
    ASSERT_EQ(0, sync("branches.yml").exit_code);
    GitManager::add_branch(
        "work/app",
        {.name = "stale", .remote = "origin", .is_current = false});
    GitManager::switch_branch("work/app", "dev");

    const auto expect_refused = [](const std::string &file) {
        const auto before = test_utils::snapshot_repo("work/app");
        const auto [exit_code, output] =
            sync("branches.yml", {"--prune-branches"});
        EXPECT_EQ(1, exit_code);
        EXPECT_TRUE(
            contains(output, "would overwrite local files: " + file + "\n"))
            << output;
        EXPECT_EQ(before, test_utils::snapshot_repo("work/app"));
    };
    test_utils::write_file("work/app/file.txt", "edited\n");
    expect_refused("file.txt");
    test_utils::stage("work/app", "file.txt");
    expect_refused("file.txt");
    GitManager::reset_hard("work/app", "HEAD");
    test_utils::write_file("work/app/added.txt", "untracked\n");
    expect_refused("added.txt");

    fs::remove("work/app/added.txt");
    EXPECT_EQ(0, sync("branches.yml", {"--prune-branches"}).exit_code);
    EXPECT_EQ("master\n", test_utils::read_file("work/app/file.txt"));
    EXPECT_FALSE(GitManager::branch_exists("work/app", "stale"));
}

TEST_F(SyncTests, PruneBranchesKeepsTheCheckedOutOneAndReposThatListNone) {
    test_utils::create_branch("origin", "stale");
    for (const char *path : {"work/listed", "work/unlisted"}) {
        GitManager::clone("origin", path);
        GitManager::add_branch(
            path,
            {.name = "stale", .remote = "origin", .is_current = false});
    }

    const auto [exit_code, output] =
        sync("prune_branches.yml", {"--prune-branches"});

    EXPECT_EQ(0, exit_code);
    EXPECT_TRUE(contains(output, "Keeping branch `master`: checked out\n"))
        << output;
    EXPECT_TRUE(GitManager::branch_exists("work/listed", "master"));
    EXPECT_TRUE(GitManager::branch_exists("work/listed", "dev"));
    EXPECT_FALSE(GitManager::branch_exists("work/listed", "stale"));
    EXPECT_TRUE(GitManager::branch_exists("work/unlisted", "master"));
    EXPECT_TRUE(GitManager::branch_exists("work/unlisted", "stale"));
}

TEST_F(SyncTests, DryRunPrintsThePlanAndChangesNothing) {
    test_utils::create_branch("origin", "stale");
    GitManager::clone("origin", "work/app");
    GitManager::add_remote("work/app", {.name = "extra", .url = "extra"});
    GitManager::add_branch(
        "work/app",
        {.name = "stale", .remote = "origin", .is_current = false});
    GitManager::switch_branch("work/app", "stale");
    test_utils::commit("work/app", "unpushed");
    test_utils::create_branch("work/app", "other");
    GitManager::switch_branch("work/app", "other");
    create_repo("work/undeclared");
    test_utils::commit("origin", "unfetched");
    test_utils::install_scenario("sync", "branches.yml");
    const auto before = test_utils::snapshot_repo(".");

    const auto preview = sync("branches.yml", {"--dry-run", "--prune"});
    EXPECT_EQ(0, preview.exit_code);
    EXPECT_EQ(
        "work/app\n"
        "  remove remote `extra`\n"
        "  change remote `origin` to origin\n"
        "  create branch `dev` tracking `origin/dev`\n"
        "  switch to branch `master`\n"
        "  remove branch `stale`\n"
        "delete repo `work/undeclared`\n",
        preview.output);
    EXPECT_EQ(before, test_utils::snapshot_repo("."));

    ASSERT_EQ(0, sync("branches.yml", {"--prune"}).exit_code);
    EXPECT_FALSE(fs::exists("work/undeclared"));
    EXPECT_FALSE(GitManager::branch_exists("work/app", "stale"));
    EXPECT_EQ(1, GitManager::get_remotes("work/app").size());
    EXPECT_EQ("Nothing would change\n", sync("branches.yml", {"-d"}).output);
    EXPECT_EQ("", sync("branches.yml", {"-d", "--quiet"}).output);
    EXPECT_EQ(1, sync("undeclared_parent.yml", {"-d"}).exit_code);
}

TEST_F(SyncTests, PruneKeepsUndeclaredParentsOfDeclaredRepos) {
    create_repo("work/app");
    create_repo("work/app/auth");
    create_repo("work/app/junk");
    create_repo("elsewhere/api");
    create_repo("work/plugins");
    fs::create_directory_symlink(
        fs::absolute("elsewhere/api"),
        "work/plugins/api");

    testing::internal::CaptureStderr();
    EXPECT_EQ(0, sync("undeclared_parent.yml", {"--prune-repos"}).exit_code);
    const std::string warnings = testing::internal::GetCapturedStderr();

    EXPECT_TRUE(contains(
        warnings,
        "Warning: keeping repo `work/app`: contains `work/app/auth`\n"
        "Warning: keeping repo `work/plugins`: contains "
        "`work/plugins/api`\n"))
        << warnings;
    EXPECT_TRUE(GitManager::is_repo("work/app/auth"));
    EXPECT_TRUE(GitManager::is_repo("work/plugins/api"));
    EXPECT_FALSE(fs::exists("work/app/junk"));
}

TEST_F(SyncTests, PruneNamesTheOutermostDeclaredRepoItKeeps) {
    create_repo("work/outer");
    create_repo("work/outer/app");
    create_repo("work/outer/app/lib");
    create_repo("work/outer/app/lib/junk");

    EXPECT_EQ(
        "delete repo `work/outer/app/lib/junk`\n"
        "keep repo `work/outer`: contains `work/outer/app`\n",
        sync("undeclared_ancestor.yml", {"-d", "--prune-repos"}).output);
}

TEST_F(SyncTests, PruneKeepsReposDeclaredInExcludedTrees) {
    create_repo("work/nested/declared");
    create_repo("work/nested/undeclared");
    create_repo("work/real/aliased");
    fs::create_directory_symlink(fs::absolute("work/real"), "alias");

    EXPECT_EQ(
        0,
        sync("overlapping_trees.yml", {"--prune-repos", "--root", "work"})
            .exit_code);

    EXPECT_TRUE(GitManager::is_repo("work/nested/declared"));
    EXPECT_TRUE(GitManager::is_repo("work/real/aliased"));
    EXPECT_FALSE(fs::exists("work/nested/undeclared"));
}

TEST_F(SyncTests, PruneKeepsReposThatHoldTheHistoryOfDeclaredRepos) {
    const fs::path work = fs::absolute("work");
    for (const char *name :
         {"main", "gitdir", "target", "redirected", "symlinked", "borrower"}) {
        create_repo("work/" + std::string(name));
    }
    create_repo("work/lender");
    create_repo("work/indirect");
    create_repo("work/undeclared");
    test_utils::add_worktree("work/main", "linked", work / "linked");
    fs::rename("work/redirected/.git", "work/gitdir/nested");
    test_utils::write_file(
        "work/redirected/.git",
        "gitdir: ../gitdir/nested\n");
    fs::rename("work/symlinked/.git", "work/target/nested");
    fs::create_directory_symlink("../target/nested", "work/symlinked/.git");
    test_utils::write_file(
        "work/borrower/.git/objects/info/alternates",
        "../../../lender/.git/objects\n");
    test_utils::write_file(
        "work/lender/.git/objects/info/alternates",
        "# comment\n" + (work / "indirect/.git/objects").string() + "\n");

    testing::internal::CaptureStderr();
    EXPECT_EQ(
        0,
        sync("shared_history.yml", {"--prune-repos", "--quiet"}).exit_code);

    EXPECT_EQ(
        "Warning: keeping repo `work/gitdir`: contains `work/redirected`\n"
        "Warning: keeping repo `work/indirect`: contains `work/borrower`\n"
        "Warning: keeping repo `work/lender`: contains `work/borrower`\n"
        "Warning: keeping repo `work/main`: contains `work/linked`\n"
        "Warning: keeping repo `work/target`: contains `work/symlinked`\n",
        testing::internal::GetCapturedStderr());
    EXPECT_FALSE(fs::exists("work/undeclared"));
}

TEST_F(SyncTests, PruneKeepsTheDirectoryOfTheConfigInUse) {
    create_repo("work/infra");
    create_repo("work/dotfiles");
    create_repo("work/undeclared");
    const std::string config = test_utils::install_scenario(
        "sync",
        "infra_config.yml",
        "work/dotfiles/configs");
    fs::create_symlink(fs::absolute(config), "work/infra/mrm.yml");

    testing::internal::CaptureStderr();
    EXPECT_EQ(
        0,
        test_utils::run_cli(
            {"mrm", "sync", "-P", "-c", "work/undeclared/../infra/mrm.yml"})
            .exit_code);

    const std::string reason = "contains `work/undeclared/../infra/mrm.yml`\n";
    EXPECT_EQ(
        "Warning: keeping repo `../dotfiles`: " + reason +
            "Warning: keeping repo `../infra`: " + reason,
        testing::internal::GetCapturedStderr());
    EXPECT_FALSE(fs::exists("work/undeclared"));
}

TEST_F(SyncTests, PruneRefusesATreeInScopeWithoutRepos) {
    create_repo("work/undeclared");
    create_repo("empty/undeclared");
    const std::string config =
        test_utils::install_scenario("sync", "missing_repos.yml");
    for (const char *root : {"work", "blank"}) {
        for (const char *option : {"--dry-run", "--prune-remotes"}) {
            EXPECT_EQ(
                "Tree `" + std::string(root) +
                    "` has no `repos`; write `repos: []` to prune every repo "
                    "in it",
                test_utils::cli_error(
                    {"mrm", "sync", "-c", config, "-P", option, "-r", root}));
        }
    }
    EXPECT_TRUE(fs::exists("work/undeclared"));
    EXPECT_EQ(0, sync("missing_repos.yml").exit_code);
    EXPECT_EQ(
        0,
        sync("missing_repos.yml", {"-P", "--root", "empty"}).exit_code);
    EXPECT_FALSE(fs::exists("empty/undeclared"));
}

TEST_F(SyncTests, ACloneThatFailsLaterStaysAndErrorsNameItsPath) {
    fs::create_directories("work/app");

    const auto [exit_code, output] = sync("fork.yml");

    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "work/app: ")) << output;
    EXPECT_FALSE(contains(output, "mrm-clone")) << output;
    EXPECT_TRUE(GitManager::is_repo("work/app"));
    EXPECT_FALSE(GitManager::get_status("work/app").has_changes);
}

TEST_F(SyncTests, ARepoNamedLikeAnUnfinishedCloneIsNeverDeleted) {
    create_repo("work/app.mrm-clone", {{"mine.txt", "unpushed\n"}});
    const auto before = test_utils::snapshot_repo("work/app.mrm-clone");

    const auto [exit_code, output] =
        sync("staging_like_names.yml", {"-j", "1"});

    EXPECT_EQ(0, exit_code) << output;
    EXPECT_TRUE(GitManager::is_repo("work/app"));
    EXPECT_EQ(before, test_utils::snapshot_repo("work/app.mrm-clone"));
}

TEST_F(SyncTests, AnUnfinishedCloneStaysUntilItIsPruned) {
    const std::string beside = "work/.mrm-clone-1";
    const std::string inside = "work/app.mrm-clone/.mrm-clone-2";
    create_repo(beside);
    create_repo(inside);
    const auto before = test_utils::snapshot_repo(inside);

    const auto [exit_code, output] = sync("staging_like_names.yml");

    EXPECT_EQ(1, exit_code);
    EXPECT_TRUE(contains(output, "[SUCCEEDED] work/app\n")) << output;
    EXPECT_TRUE(contains(output, inside)) << output;
    EXPECT_TRUE(fs::exists(beside));
    EXPECT_EQ(before, test_utils::snapshot_repo(inside));
    const std::string found =
        test_utils::run_cli({"mrm", "find", "work"}).output;
    EXPECT_TRUE(contains(found, ".mrm-clone-1")) << found;
    EXPECT_TRUE(contains(found, ".mrm-clone-2")) << found;

    EXPECT_EQ(0, sync("staging_like_names.yml", {"-P"}).exit_code);
    EXPECT_FALSE(fs::exists(beside));
    EXPECT_FALSE(fs::exists(inside));
    EXPECT_TRUE(GitManager::is_repo("work/app.mrm-clone"));
}

TEST_F(SyncTests, ACancelledPruneStopsBeforeTheNextDeletion) {
    create_repo("work/undeclared");
    const SyncPlan plan{
        .repos = {},
        .pruned = {{.label = "undeclared", .path = "work/undeclared"}},
        .kept = {},
        .prune_errors = {},
        .holders = {},
    };
    {
        const test_utils::CancelledRun cancelled;
        EXPECT_TRUE(prune_repos(plan));
        EXPECT_TRUE(fs::exists("work/undeclared"));
    }
    EXPECT_TRUE(prune_repos(plan));
    EXPECT_FALSE(fs::exists("work/undeclared"));
}

TEST_F(SyncTests, PruneChecksEachDirectoryAgainBeforeDeletingIt) {
    create_repo("work/app");
    create_repo("work/outer/lib");
    create_repo("work/undeclared");
    fs::create_directory_symlink("work", "alias");

    testing::internal::CaptureStderr();
    EXPECT_TRUE(prune_repos({
        .repos = {},
        .pruned =
            {
                {.label = "app", .path = "work/app"},
                {.label = "outer", .path = "work/outer"},
                {.label = "undeclared", .path = "work/undeclared"},
            },
        .kept = {},
        .holders =
            {
                {"alias/app", "work/App"},
                {"alias/missing", "work/missing"},
                {"alias/outer", "work/Outer/lib"},
            },
    }));

    EXPECT_EQ(
        "Warning: keeping repo `app`: contains `work/App`\n"
        "Warning: keeping repo `outer`: contains `work/Outer/lib`\n",
        testing::internal::GetCapturedStderr());
    EXPECT_TRUE(GitManager::is_repo("work/app"));
    EXPECT_TRUE(GitManager::is_repo("work/outer/lib"));
    EXPECT_FALSE(fs::exists("work/undeclared"));
}

TEST_F(SyncTests, ReposThatAppearOrDisappearDuringSyncFail) {
    create_repo("elsewhere");
    GitManager::switch_branch("origin", "dev");
    fs::create_directory_symlink("../../elsewhere", "origin/linked");
    test_utils::commit("origin", "link");

    const auto appeared = sync("linked_child.yml", {"--jobs", "1"});
    EXPECT_EQ(1, appeared.exit_code);
    EXPECT_TRUE(contains(
        appeared.output,
        "[FAILED] work/app/linked\n"
        "  - Changed during sync: a repository is now on disk\n"))
        << appeared.output;

    ASSERT_TRUE(GitManager::is_repo("work/app/linked"));
    GitManager::switch_branch("origin", "master");
    const auto disappeared = sync("linked_child_removed.yml", {"--jobs", "1"});
    EXPECT_EQ(1, disappeared.exit_code);
    EXPECT_TRUE(contains(
        disappeared.output,
        "[FAILED] work/app/linked\n"
        "  - Changed during sync: the repository is no longer on disk\n"))
        << disappeared.output;
    EXPECT_TRUE(GitManager::is_repo("elsewhere"));
}

TEST_F(SyncTests, ReposThatCannotBeOpenedFailAndStayUnchanged) {
    GitManager::clone("origin", "work/app");
    GitManager::clone("origin", "work/app/lib");
    GitManager::clone("origin", "other/tool");
    create_repo("work/junk");
    test_utils::append_to_config("work/app", "[broken\n");
    const auto before = test_utils::snapshot_repo("work/app/.git");
    const std::string reason =
        "Failed to open repository in " +
        (fs::weakly_canonical("work") / "app").string() +
        ": failed to parse config file: missing ']' in section header";
    const std::string refusal =
        "Deleting no repo: cannot read declared repo `work/app`: " + reason;

    const auto preview = sync("unreadable_repos.yml", {"--dry-run"});
    EXPECT_EQ(1, preview.exit_code);
    EXPECT_TRUE(contains(preview.output, "work/app\n  error: " + reason))
        << preview.output;
    EXPECT_FALSE(contains(preview.output, "clone")) << preview.output;

    const auto synced = sync("unreadable_repos.yml");
    EXPECT_EQ(1, synced.exit_code);
    EXPECT_TRUE(contains(synced.output, "[FAILED] work/app\n  - " + reason))
        << synced.output;
    EXPECT_TRUE(contains(synced.output, "[SUCCEEDED] work/app/lib\n"));

    for (const char *root : {"work", "other"}) {
        const auto pruned_preview =
            sync("unreadable_repos.yml", {"-d", "-P", "--root", root});
        EXPECT_EQ(1, pruned_preview.exit_code);
        EXPECT_TRUE(contains(pruned_preview.output, "error: " + refusal))
            << pruned_preview.output;
        EXPECT_FALSE(contains(pruned_preview.output, "delete repo"));

        testing::internal::CaptureStderr();
        EXPECT_EQ(
            1,
            sync("unreadable_repos.yml", {"-P", "--root", root}).exit_code);
        const std::string errors = testing::internal::GetCapturedStderr();
        EXPECT_TRUE(contains(errors, "Error: " + refusal)) << errors;
    }
    EXPECT_EQ(before, test_utils::snapshot_repo("work/app/.git"));
    EXPECT_TRUE(GitManager::is_repo("work/junk"));
}

TEST_F(SyncTests, RemotesAsConfiguredSettle) {
    GitManager::clone("origin", "work/app");
    GitManager::set_remote_url(
        "work/app",
        {.name = "origin", .url = "short:origin"});
    test_utils::append_to_config(
        "work/app",
        "[url \"" + fs::absolute("origin").string() +
            "\"]\n\tinsteadOf = short:origin\n"
            "[remote \"mirror\"]\n\tpushurl = short:mirror\n");

    EXPECT_EQ(
        0,
        test_utils::run_cli({"mrm", "find", "work", "--save", "mrm.yml"})
            .exit_code);
    const std::string saved = test_utils::read_file("mrm.yml");
    EXPECT_TRUE(contains(saved, "url: short:origin\n")) << saved;

    const auto difference =
        test_utils::run_cli({"mrm", "diff", "--config", "mrm.yml"});
    EXPECT_EQ(0, difference.exit_code);
    EXPECT_EQ("", difference.output);

    const std::string config = test_utils::read_file("work/app/.git/config");
    EXPECT_EQ(
        "Nothing would change\n",
        test_utils::run_cli(
            {"mrm", "sync", "--config", "mrm.yml", "--prune", "--dry-run"})
            .output);
    EXPECT_EQ(
        0,
        test_utils::run_cli({"mrm", "sync", "--config", "mrm.yml", "--prune"})
            .exit_code);
    EXPECT_EQ(config, test_utils::read_file("work/app/.git/config"));
}
