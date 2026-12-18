#include "command/diff.hpp"
#include "command/find.hpp"
#include "test_utils.hpp"
#include "util/command_options.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
const GitGuard git_guard;
using test_utils::contains;

void install_config(const std::string &name) {
    test_utils::write_file("mrm.yml", test_utils::read_scenario("diff", name));
}

void track_branch(const std::string &path, const std::string &branch) {
    std::ofstream config(fs::path(path) / ".git" / "config", std::ios::app);
    config << "[branch \"" << branch << "\"]\n"
           << "\tremote = origin\n"
           << "\tmerge = refs/heads/" << branch << "\n";
}

void create_repo(const std::string &path) {
    const std::string name = fs::path(path).filename().string();
    GitManager::init(path, "master");
    GitManager::commit(path, "init");
    GitManager::add_remote(
        path,
        Remote{
            .name = "origin",
            .url = "https://example.com/" + name + ".git",
        });
    track_branch(path, "master");
}

std::string diff_output(const DiffOptions &options) {
    testing::internal::CaptureStdout();
    int result = -1;
    try {
        result = run_diff(options);
    } catch (...) {
        testing::internal::GetCapturedStdout();
        throw;
    }
    const std::string output = testing::internal::GetCapturedStdout();
    EXPECT_EQ(0, result);
    return output;
}

std::string diff_error(const DiffOptions &options) {
    testing::internal::CaptureStdout();
    std::string error;
    try {
        run_diff(options);
    } catch (const std::exception &e) {
        error = e.what();
    }
    EXPECT_EQ("", testing::internal::GetCapturedStdout());
    EXPECT_NE("", error);
    return error;
}

class RestrictedPath {
  public:
    RestrictedPath(fs::path path, fs::perms perms) : path_(std::move(path)) {
        fs::permissions(path_, perms);
    }
    ~RestrictedPath() {
        std::error_code ec;
        fs::permissions(path_, fs::perms::owner_all, ec);
    }
    RestrictedPath(const RestrictedPath &) = delete;
    RestrictedPath &operator=(const RestrictedPath &) = delete;

    bool effective() const {
        if (!fs::is_directory(path_)) {
            return !std::ifstream(path_).is_open();
        }
        std::error_code ec;
        const fs::directory_iterator entries(path_, ec);
        return static_cast<bool>(ec);
    }

  private:
    fs::path path_;
};

class DiffTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("work/api");
        create_repo("work/app");
    }

    const DiffOptions &options() const {
        return options_;
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-diff-tests"};
    DiffOptions options_{.config_file = "mrm.yml"};
};
} // namespace

TEST_F(DiffTests, PrintsNothingRightAfterFindSave) {
    ASSERT_EQ(0, run_find({"work"}, "mrm.yml"));
    EXPECT_EQ("", diff_output(options()));
    EXPECT_EQ(
        test_utils::read_scenario("diff", "workspace.yml"),
        test_utils::read_file("mrm.yml"));
}

TEST_F(DiffTests, RepoMissingFromConfigIsAdded) {
    install_config("workspace_api_only.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(patch.starts_with("--- a/mrm.yml\n+++ b/mrm.yml\n@@ "));
    EXPECT_TRUE(contains(patch, "@@ work/app\n"));
    EXPECT_TRUE(contains(patch, "\n+      - name: app\n"));
    EXPECT_FALSE(contains(patch, "\n-  "));
}

TEST_F(DiffTests, RepoMissingFromDiskIsRemoved) {
    install_config("workspace.yml");
    fs::remove_all("work/app");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "@@ work/app\n"));
    EXPECT_TRUE(contains(patch, "\n-      - name: app\n"));
    EXPECT_FALSE(contains(patch, "\n+  "));
}

TEST_F(DiffTests, MissingTreeRootRemovesItsRepos) {
    install_config("workspace_extra_tree.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "\n-      - name: cli\n"));
    EXPECT_TRUE(contains(patch, "\n   - root: gone\n"));
}

TEST_F(DiffTests, TreeWithoutReposKeyIsAnEmptyTree) {
    install_config("tree_without_repos.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "@@ work\n"));
    EXPECT_TRUE(contains(patch, "\n-trees: [{ root: work }]\n"));
    EXPECT_TRUE(contains(patch, "\n+      - name: app\n"));
}

TEST_F(DiffTests, ChangedRemoteUrl) {
    install_config("workspace_url_changed.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "@@ work/app\n"));
    EXPECT_TRUE(contains(
        patch,
        "\n-            url: https://example.com/old-app.git\n"
        "+            url: https://example.com/app.git\n"));
}

TEST_F(DiffTests, ChangedBranchSet) {
    install_config("workspace_branches_changed.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "@@ work/app\n"));
    EXPECT_TRUE(contains(patch, "\n-          - name: develop\n"));
}

TEST_F(DiffTests, ChangedCurrentBranch) {
    install_config("workspace_current_changed.yml");
    EXPECT_TRUE(contains(
        diff_output(options()),
        "\n-            is_current: false\n"
        "+            is_current: true\n"));
}

TEST_F(DiffTests, HandWrittenFormattingAndCommentsAreChanges) {
    install_config("hand_written.yml");
    const std::string patch = diff_output(options());
    EXPECT_TRUE(contains(patch, "\n-# managed by hand\n"));
    EXPECT_TRUE(contains(patch, "\n-      # the api\n"));
    EXPECT_TRUE(contains(
        patch,
        "\n-          - { name: master, remote: origin, "
        "is_current: true }\n"));
}

TEST_F(DiffTests, TreeRootsAreKeptAsWritten) {
    install_config("root_as_written.yml");
    EXPECT_EQ("", diff_output(options()));
}

TEST_F(DiffTests, DepthLimitsApplyToTheDiskScanOnly) {
    create_repo("work/api/nested");
    ASSERT_EQ(0, run_find({"work"}, "mrm.yml"));
    EXPECT_EQ("", diff_output(options()));

    const std::string shallow =
        diff_output({.config_file = "mrm.yml", .max_depth = 1});
    EXPECT_TRUE(contains(shallow, "\n-      - name: api/nested\n"));
    EXPECT_FALSE(contains(shallow, "\n-      - name: app\n"));

    const std::string deep =
        diff_output({.config_file = "mrm.yml", .min_depth = 2});
    EXPECT_TRUE(contains(deep, "\n-      - name: app\n"));
    EXPECT_FALSE(contains(deep, "\n-      - name: api/nested\n"));
}

TEST_F(DiffTests, ReadsRemoteConfigReferences) {
    GitManager::init("infra", "master");
    test_utils::write_file(
        "infra/repos.yml",
        test_utils::read_scenario("diff", "workspace_api_only.yml"));
    GitManager::commit("infra", "add config");

    const std::string source =
        fs::absolute("infra").generic_string() + "//repos.yml";
    const std::string patch = diff_output({.config_file = source});
    EXPECT_TRUE(patch.starts_with("--- a/repos.yml\n+++ b/repos.yml\n"));
    EXPECT_TRUE(contains(patch, "\n+      - name: app\n"));
}

TEST_F(DiffTests, HeaderPathIsRelativeSoThePatchApplies) {
    install_config("workspace_api_only.yml");
    const std::string header = "--- a/mrm.yml\n+++ b/mrm.yml\n";
    EXPECT_TRUE(diff_output({.config_file = "./mrm.yml"}).starts_with(header));
    EXPECT_TRUE(diff_output({.config_file = fs::absolute("mrm.yml").string()})
                    .starts_with(header));
}

TEST_F(DiffTests, HeaderIsTheFileNameForConfigsOutsideTheCurrentDirectory) {
    fs::create_directories("configs/team");
    const fs::path source =
        fs::path(TEST_RESOURCES_DIR) / "scenarios/diff/workspace_api_only.yml";
    for (const char *path : {"outer.yml", "configs/team/inner.yml"}) {
        fs::copy_file(source, path);
    }
    const std::string outer = fs::absolute("outer.yml").string();
    EXPECT_TRUE(diff_output({.config_file = "configs/team/inner.yml"})
                    .starts_with(
                        "--- a/configs/team/inner.yml\n"
                        "+++ b/configs/team/inner.yml\n"));

    const test_utils::CurrentPathGuard guard;
    fs::current_path("configs");
    const std::string header = "--- a/outer.yml\n+++ b/outer.yml\n";
    EXPECT_TRUE(
        diff_output({.config_file = "../outer.yml"}).starts_with(header));
    EXPECT_TRUE(diff_output({.config_file = outer}).starts_with(header));
    EXPECT_TRUE(diff_output({.config_file = "../configs/team/inner.yml"})
                    .starts_with("--- a/team/inner.yml\n"));
}

TEST_F(DiffTests, LeavesTheConfigUntouched) {
    install_config("hand_written.yml");
    diff_output(options());
    EXPECT_EQ(
        test_utils::read_scenario("diff", "hand_written.yml"),
        test_utils::read_file("mrm.yml"));
}

TEST_F(DiffTests, MissingConfigFails) {
    EXPECT_TRUE(contains(diff_error(options()), "mrm.yml"));
}

TEST_F(DiffTests, MalformedConfigsFail) {
    for (const char *name : {
             "config/malformed_trees.yml",
             "config/missing_trees.yml",
             "diff/scalar_trees.yml",
             "diff/scalar_repos.yml",
             "diff/repo_without_name.yml",
         }) {
        const DiffOptions malformed{
            .config_file =
                std::string(TEST_RESOURCES_DIR) + "/scenarios/" + name,
        };
        EXPECT_TRUE(contains(diff_error(malformed), name)) << name;
    }
}

TEST_F(DiffTests, UnopenableRepoFails) {
    install_config("workspace.yml");
    fs::remove("work/app/.git/HEAD");
    EXPECT_TRUE(contains(diff_error(options()), "work/app"));
}

TEST_F(DiffTests, UnopenableRepoOutsideDepthRangeIsNotRead) {
    create_repo("work/api/nested");
    install_config("workspace.yml");
    fs::remove("work/api/nested/.git/HEAD");
    EXPECT_EQ("", diff_output({.config_file = "mrm.yml", .max_depth = 1}));
}

TEST_F(DiffTests, DeclaredRepoWithUnreadableGitDirectoryFails) {
    install_config("workspace.yml");
    const RestrictedPath blocked("work/app/.git", fs::perms::none);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    EXPECT_TRUE(contains(diff_error(options()), "work/app"));
}

TEST_F(DiffTests, RepoWithUnreadableMetadataFails) {
    install_config("workspace.yml");
    for (const char *name : {"config", "refs/heads"}) {
        const fs::path path = fs::path("work/app/.git") / name;
        const RestrictedPath blocked(path, fs::perms::none);
        if (!blocked.effective()) {
            GTEST_SKIP() << "permissions are not enforced";
        }
        EXPECT_TRUE(contains(diff_error(options()), "work/app")) << name;
    }
}

TEST_F(DiffTests, UnreadableTrackedBranchFails) {
    const std::vector<std::string> branches{"develop", "feature/x"};
    for (const auto &branch : branches) {
        GitManager::create_branch("work/app", branch);
        track_branch("work/app", branch);
        ASSERT_EQ(0, run_find({"work"}, "mrm.yml"));
        ASSERT_EQ("", diff_output(options()));

        const fs::path ref = fs::path("work/app/.git/refs/heads") / branch;
        const std::string target = test_utils::read_file(ref);
        for (const char *content : {"", "junk\n"}) {
            test_utils::write_file(ref, content);
            EXPECT_TRUE(contains(diff_error(options()), "work/app")) << branch;
        }
        test_utils::write_file(ref, target);

        const RestrictedPath blocked(ref, fs::perms::none);
        if (blocked.effective()) {
            EXPECT_TRUE(contains(diff_error(options()), "work/app")) << branch;
        }
    }
}

TEST_F(DiffTests, PackedAndDeletedBranchesAreReadable) {
    GitManager::create_branch("work/app", "feature/x");
    track_branch("work/app", "feature/x");
    track_branch("work/app", "feature");
    track_branch("work/app", "deleted");
    ASSERT_EQ(0, run_find({"work"}, "mrm.yml"));

    const fs::path git_dir = "work/app/.git";
    const fs::path ref = git_dir / "refs/heads/feature/x";
    test_utils::write_file(
        git_dir / "packed-refs",
        test_utils::read_file(ref).substr(0, GIT_OID_SHA1_HEXSIZE) +
            " refs/heads/feature/x\n");
    fs::remove(ref);
    EXPECT_EQ("", diff_output(options()));
}

TEST_F(DiffTests, DeclaredRepoBelowUnreadableDirectoryFails) {
    create_repo("work/vault/web");
    install_config("workspace_hidden_repo.yml");
    for (const fs::perms perms : {fs::perms::none, fs::perms::owner_exec}) {
        const RestrictedPath blocked("work/vault", perms);
        if (!blocked.effective()) {
            GTEST_SKIP() << "permissions are not enforced";
        }
        EXPECT_TRUE(contains(diff_error(options()), "work/vault/web"));
    }
}

TEST_F(DiffTests, HiddenRepoOutsideDepthRangeIsIgnored) {
    install_config("workspace.yml");
    const RestrictedPath blocked("work/app/.git", fs::perms::none);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    const std::string patch =
        diff_output({.config_file = "mrm.yml", .max_depth = 0});
    EXPECT_TRUE(contains(patch, "\n-      - name: app\n"));
}

TEST_F(DiffTests, UndeclaredUnreadableDirectoryIsIgnored) {
    install_config("workspace.yml");
    fs::create_directories("work/vault");
    const RestrictedPath blocked("work/vault", fs::perms::none);
    EXPECT_EQ("", diff_output(options()));
}

TEST_F(DiffTests, AliasRunsTheCommand) {
    install_config("workspace_api_only.yml");
    const auto [result, output] =
        test_utils::run_cli({"mrm", "di", "--config", "mrm.yml"});
    EXPECT_EQ(0, result);
    EXPECT_TRUE(contains(output, "\n+      - name: app\n"));
}
