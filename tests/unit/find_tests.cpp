#include "command/find.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <exception>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
const GitGuard git_guard;

namespace {
using test_utils::contains;
using test_utils::create_repo;
using test_utils::RestrictedPath;
using test_utils::TempDir;

struct FailedFind {
    std::string error;
    std::string output;
};

FailedFind failed_find(std::vector<std::string> args) {
    args.insert(args.begin(), {"mrm", "find"});
    std::vector<char *> argv;
    argv.reserve(args.size());
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    std::string error;
    test_utils::StdoutCapture capture;
    try {
        parse_cli(static_cast<int>(argv.size()), argv.data());
    } catch (const std::exception &e) {
        error = e.what();
    }
    return {
        .error = error,
        .output = capture.finish(),
    };
}

class RefusedFindTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("work/api");
        create_repo("work/app");
        test_utils::install_scenario("diff", "workspace.yml");
    }

    static void expect_refused(
        const std::vector<std::string> &paths,
        const std::string &reason) {
        const auto printed = failed_find(paths);
        EXPECT_TRUE(contains(printed.error, reason)) << printed.error;
        EXPECT_EQ("", printed.output);

        expect_save_refused(paths, reason);
    }

    static void expect_save_refused(
        const std::vector<std::string> &paths,
        const std::string &reason) {
        std::vector<std::string> args = paths;
        args.insert(args.end(), {"--save", "workspace.yml"});
        const auto saved = failed_find(args);
        EXPECT_TRUE(contains(saved.error, reason)) << saved.error;
        EXPECT_EQ("", saved.output);
        EXPECT_EQ(
            test_utils::read_scenario("diff", "workspace.yml"),
            test_utils::read_file("workspace.yml"));
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-find-tests"};
};
} // namespace

TEST(FindTests, MultiplePathsBecomeMultipleTrees) {
    TempDir temp;
    const fs::path first = temp.path() / "first";
    const fs::path second = temp.path() / "second";
    const fs::path output = temp.path() / "repos.yml";
    fs::create_directories(first);
    fs::create_directories(second);

    const std::vector<std::string> paths = {first.string(), second.string()};
    ASSERT_EQ(0, run_find(paths, output.string()));

    const std::vector<Tree> trees = get_config(output.string());
    ASSERT_EQ(2, trees.size());
    EXPECT_EQ(first.lexically_normal().string(), trees[0].root);
    EXPECT_EQ(second.lexically_normal().string(), trees[1].root);
}

TEST(NormalizePathTests, StripsTrailingSlashFromCompletedPath) {
    EXPECT_EQ("fork/moqui-framework", normalize_path("fork/moqui-framework/"));
    EXPECT_EQ("fork", normalize_path("./fork/"));
    EXPECT_EQ("a/b", normalize_path("a/b/./"));
}

TEST(NormalizePathTests, PreservesRootAndDotPaths) {
    EXPECT_EQ("/", normalize_path("/"));
    EXPECT_EQ(".", normalize_path("."));
    EXPECT_EQ(".", normalize_path("./"));
}

TEST(FindTests, TrailingSlashRootMatchesFilter) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path output = temp.path() / "repos.yml";
    fs::create_directories(root);
    GitManager::init(root.string(), "master");

    ASSERT_EQ(0, run_find({root.string() + "/"}, output.string()));

    const std::vector<Tree> trees = get_config(output.string());
    ASSERT_EQ(1, trees.size());
    EXPECT_NE('/', trees[0].root.back());
    EXPECT_EQ(root.lexically_normal().string(), trees[0].root);
}

TEST(FindTests, EmptyPathsDefaultToCurrentDirectory) {
    test_utils::ScopedTempCwd scratch;
    const fs::path output = scratch.path() / "repos.yml";

    ASSERT_EQ(0, run_find({}, output.string()));

    const std::vector<Tree> trees = get_config(output.string());
    ASSERT_EQ(1, trees.size());
    EXPECT_EQ(".", trees[0].root);
}

TEST(FindTests, RootThatIsItselfARepoIsIncluded) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    fs::create_directories(root);
    GitManager::init(root.string(), "master");

    const std::vector<Repo> repos = find_repos(root.string());
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ(".", repos[0].name);
    EXPECT_EQ(fs::canonical(root / repos[0].name), fs::canonical(root));
}

TEST(FindTests, MindepthExcludesRootButKeepsNested) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path nested = root / "child";
    fs::create_directories(nested);
    GitManager::init(root.string(), "master");
    GitManager::init(nested.string(), "master");

    const std::vector<Repo> included = find_repos(root.string());
    ASSERT_EQ(2, included.size());
    EXPECT_EQ(".", included[0].name);
    EXPECT_EQ("child", included[1].name);

    const std::vector<Repo> excluded = find_repos(root.string(), 1);
    ASSERT_EQ(1, excluded.size());
    EXPECT_EQ("child", excluded[0].name);
}

TEST(FindTests, MaxdepthZeroKeepsOnlyRoot) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path nested = root / "child";
    fs::create_directories(nested);
    GitManager::init(root.string(), "master");
    GitManager::init(nested.string(), "master");

    const std::vector<Repo> repos = find_repos(root.string(), 0, 0);
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ(".", repos[0].name);
}

TEST(FindTests, MaxdepthLimitsNestedRepos) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path child = root / "child";
    const fs::path grandchild = child / "grandchild";
    fs::create_directories(grandchild);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");
    GitManager::init(grandchild.string(), "master");

    const std::vector<Repo> shallow = find_repos(root.string(), 0, 1);
    ASSERT_EQ(2, shallow.size());
    EXPECT_EQ(".", shallow[0].name);
    EXPECT_EQ("child", shallow[1].name);

    const std::vector<Repo> deep = find_repos(root.string(), 0, 2);
    ASSERT_EQ(3, deep.size());
    EXPECT_EQ(".", deep[0].name);
    EXPECT_EQ("child", deep[1].name);
    EXPECT_EQ("child/grandchild", deep[2].name);
}

TEST(FindTests, DepthRangeKeepsOnlyRequestedLevel) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path child = root / "child";
    const fs::path grandchild = child / "grandchild";
    fs::create_directories(grandchild);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");
    GitManager::init(grandchild.string(), "master");

    const std::vector<Repo> repos = find_repos(root.string(), 1, 1);
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ("child", repos[0].name);
}

TEST(FindTests, DepthIgnoresIntermediateDirectories) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path child = root / "layers" / "deep" / "child";
    fs::create_directories(child);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");

    const std::vector<Repo> shallow = find_repos(root.string(), 0, 1);
    ASSERT_EQ(2, shallow.size());
    EXPECT_EQ(".", shallow[0].name);
    EXPECT_EQ("layers/deep/child", shallow[1].name);

    const std::vector<Repo> child_only = find_repos(root.string(), 1, 1);
    ASSERT_EQ(1, child_only.size());
    EXPECT_EQ("layers/deep/child", child_only[0].name);

    EXPECT_TRUE(find_repos(root.string(), 2).empty());
}

TEST(FindTests, DepthFollowsRepositoryAncestry) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path child = root / "vendor" / "plugins" / "app";
    const fs::path grandchild = child / "libs" / "dep";
    fs::create_directories(grandchild);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");
    GitManager::init(grandchild.string(), "master");

    const std::vector<Repo> shallow = find_repos(root.string(), 0, 1);
    ASSERT_EQ(2, shallow.size());
    EXPECT_EQ(".", shallow[0].name);
    EXPECT_EQ("vendor/plugins/app", shallow[1].name);

    const std::vector<Repo> deep = find_repos(root.string(), 0, 2);
    ASSERT_EQ(3, deep.size());
    EXPECT_EQ("vendor/plugins/app", deep[1].name);
    EXPECT_EQ("vendor/plugins/app/libs/dep", deep[2].name);

    const std::vector<Repo> grandchild_only = find_repos(root.string(), 2, 2);
    ASSERT_EQ(1, grandchild_only.size());
    EXPECT_EQ("vendor/plugins/app/libs/dep", grandchild_only[0].name);
}

TEST(FindTests, TopLevelReposStartAtOneWhenRootIsNotRepo) {
    TempDir temp;
    const fs::path root = temp.path() / "root";
    const fs::path child = root / "layers" / "deep" / "child";
    fs::create_directories(child);
    GitManager::init(child.string(), "master");

    EXPECT_TRUE(find_repos(root.string(), 0, 0).empty());

    const std::vector<Repo> repos = find_repos(root.string(), 1, 1);
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ("layers/deep/child", repos[0].name);

    EXPECT_TRUE(find_repos(root.string(), 2).empty());
}

TEST(FindTests, TrailingSlashRootComputesRepositoryDepth) {
    TempDir temp;
    const fs::path root = temp.path() / "root";
    const fs::path child = root / "layers" / "child";
    fs::create_directories(child);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");

    const std::vector<Repo> repos = find_repos(root.string() + "/", 0, 1);
    ASSERT_EQ(2, repos.size());
    EXPECT_EQ(".", repos[0].name);
    EXPECT_EQ("layers/child", repos[1].name);
}

TEST(FindTests, TrailingSlashRootWithoutRootRepoComputesDepth) {
    TempDir temp;
    const fs::path root = temp.path() / "root";
    const fs::path child = root / "layers" / "child";
    fs::create_directories(child);
    GitManager::init(child.string(), "master");

    const std::vector<Repo> repos = find_repos(root.string() + "/", 0, 1);
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ("layers/child", repos[0].name);
}

TEST(FindTests, RunFindHonorsMaxdepth) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path child = root / "child";
    const fs::path grandchild = child / "grandchild";
    const fs::path output = temp.path() / "repos.yml";
    fs::create_directories(grandchild);
    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");
    GitManager::init(grandchild.string(), "master");

    ASSERT_EQ(0, run_find({root.string()}, output.string(), 0, 1));

    const std::vector<Tree> trees = get_config(output.string());
    ASSERT_EQ(1, trees.size());
    ASSERT_EQ(2, trees[0].repos.size());
    EXPECT_EQ(".", trees[0].repos[0].name);
    EXPECT_EQ("child", trees[0].repos[1].name);
}

TEST(FindTests, SkipsSymbolicLinkToRepository) {
    TempDir temp;
    const fs::path root = temp.path() / "root";
    const fs::path repo = root / "repo";
    fs::create_directories(repo / ".openclaw");
    GitManager::init(repo.string(), "master");
    fs::create_directory_symlink("..", repo / ".openclaw" / "repo");

    const std::vector<Repo> repos = find_repos(root.string());
    ASSERT_EQ(1, repos.size());
    EXPECT_EQ("repo", repos[0].name);
}

TEST(FindTests, RootRepoNameRoundTrips) {
    TempDir temp;
    const fs::path root = temp.path() / "repo";
    const fs::path output = temp.path() / "repos.yml";
    fs::create_directories(root);
    GitManager::init(root.string(), "master");

    ASSERT_EQ(0, run_find({root.string()}, output.string()));

    const std::vector<Tree> trees = get_config(output.string());
    ASSERT_EQ(1, trees.size());
    ASSERT_EQ(1, trees[0].repos.size());
    EXPECT_EQ(".", trees[0].repos[0].name);
}

TEST(FindTests, UnlistedDirectoryIsReportedAndSkipped) {
    const test_utils::ScopedTempCwd scratch;
    create_repo("work/api");
    create_repo("work/vault/hidden");
    for (const fs::perms perms : {fs::perms::none, fs::perms::owner_exec}) {
        const RestrictedPath blocked("work/vault", perms);
        if (!blocked.effective()) {
            GTEST_SKIP() << "permissions are not enforced";
        }

        test_utils::StderrCapture capture;
        const auto [result, output] =
            test_utils::run_cli({"mrm", "find", "work", "--save", "mrm.yml"});
        const std::string errors = capture.finish();

        EXPECT_EQ(0, result);
        EXPECT_TRUE(contains(errors, "Warning: cannot list work/vault: "));
        const std::vector<Tree> trees = get_config("mrm.yml");
        ASSERT_EQ(1, trees.size());
        ASSERT_EQ(1, trees[0].repos.size());
        EXPECT_EQ("api", trees[0].repos[0].name);
    }
}

TEST(FindTests, DepthOptionsLeaveOutUnreadableRepos) {
    const test_utils::ScopedTempCwd scratch;
    create_repo("work/api");
    create_repo("work/api/nested");
    const RestrictedPath blocked("work/api/nested/.git", fs::perms::none);

    const auto [result, output] =
        test_utils::run_cli({"mrm", "find", "work", "--maxdepth", "1"});

    EXPECT_EQ(0, result);
    EXPECT_TRUE(contains(output, "name: api\n"));
    EXPECT_FALSE(contains(output, "nested"));
}

TEST_F(RefusedFindTests, PathThatIsNotADirectory) {
    expect_refused({"absent"}, "Cannot scan absent");
    expect_refused({"work", "absent"}, "Cannot scan absent");
    expect_refused({"workspace.yml"}, "Cannot scan workspace.yml");
}

TEST_F(RefusedFindTests, RepoWithCorruptConfig) {
    test_utils::write_file("work/app/.git/config", "[remote\n");
    expect_refused({"work"}, "Cannot read repository work/app");
}

TEST_F(RefusedFindTests, RepoWithUnreadableGitDirectory) {
    if (!RestrictedPath("work/app/.git", fs::perms::none).effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    const std::vector<std::pair<std::string, fs::perms>> restrictions{
        {"work/app/.git", fs::perms::none},
        {"work/app/.git", fs::perms::owner_exec},
        {"work/app", fs::perms::owner_read},
    };
    for (const auto &[path, perms] : restrictions) {
        const RestrictedPath blocked(path, perms);
        expect_refused({"work"}, "Cannot read repository work/app");
    }
}

TEST_F(RefusedFindTests, SavingOverADeclaredRepoThatCannotBeListed) {
    fs::create_directory_symlink("work", "alias");
    const std::vector<std::vector<std::string>> spellings{
        {"work"},
        {"alias"},
        {"."},
        {fs::absolute("work").string()},
        {"work/api", "./work/"},
        {"--maxdepth", "1", "work"},
    };
    const RestrictedPath blocked("work/app", fs::perms::none);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    for (const auto &paths : spellings) {
        expect_save_refused(paths, "app: permission denied");
    }
    EXPECT_EQ("", failed_find({"work"}).error);
    EXPECT_EQ("", failed_find({"work", "--save", "new.yml"}).error);
}

TEST_F(RefusedFindTests, SavingOverADeclaredRepoInADirectoryThatIsClosed) {
    create_repo("work/vault/web");
    test_utils::install_scenario("diff", "workspace_hidden_repo.yml");
    fs::create_directory_symlink("work", "alias");
    const RestrictedPath blocked("work/vault", fs::perms::none);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    for (const std::string path : {"work", "alias"}) {
        const std::vector<std::string> args{
            path,
            "--save",
            "workspace_hidden_repo.yml",
        };
        EXPECT_TRUE(contains(
            failed_find(args).error,
            "Cannot read repository " + path + "/vault/web"));
    }
    EXPECT_EQ("", failed_find({"work", "--save", "workspace.yml"}).error);
}

TEST_F(RefusedFindTests, SavingOverAFileThatCannotBeRead) {
    const RestrictedPath blocked("workspace.yml", fs::perms::owner_write);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    EXPECT_TRUE(contains(
        failed_find({"work", "--save", "workspace.yml"}).error,
        "workspace.yml"));
}

TEST_F(RefusedFindTests, SavingOverAnInvalidConfigThatMayDeclareAHiddenRepo) {
    test_utils::install_scenario("config", "malformed_trees.yml");
    {
        const RestrictedPath blocked("work/app", fs::perms::none);
        if (!blocked.effective()) {
            GTEST_SKIP() << "permissions are not enforced";
        }
        const auto saved =
            failed_find({"work", "--save", "malformed_trees.yml"});
        EXPECT_TRUE(contains(
            saved.error,
            "Cannot save to malformed_trees.yml: it may declare a repository "
            "in work/app, which cannot be listed. Invalid config file "))
            << saved.error;
        EXPECT_EQ("", saved.output);
        EXPECT_EQ(
            test_utils::read_scenario("config", "malformed_trees.yml"),
            test_utils::read_file("malformed_trees.yml"));
        EXPECT_EQ("", failed_find({"work"}).error);
    }
    EXPECT_EQ("", failed_find({"work", "--save", "malformed_trees.yml"}).error);
    EXPECT_EQ(2, get_config("malformed_trees.yml").front().repos.size());
}

TEST_F(RefusedFindTests, SavingOnlyFailsForDeclaredReposInTheScan) {
    test_utils::install_scenario("config", "malformed_trees.yml");
    test_utils::write_file("empty.yml", "");
    const RestrictedPath blocked("work/app", fs::perms::none);
    for (const auto &args : std::vector<std::vector<std::string>>{
             {"work/api", "--save", "malformed_trees.yml"},
             {"work/api", "--save", "workspace.yml"},
             {"work", "--maxdepth", "0", "--save", "workspace.yml"},
             {"work", "--save", "empty.yml"},
         }) {
        EXPECT_EQ("", failed_find(args).error);
    }
}

TEST_F(RefusedFindTests, PathThatCannotBeListed) {
    const RestrictedPath blocked("work", fs::perms::owner_exec);
    if (!blocked.effective()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    expect_refused({"work"}, "Cannot scan work");
}

TEST_F(RefusedFindTests, WalkThatFails) {
    constexpr int DEPTH_BEYOND_PATH_LIMIT = 25;
    constexpr int NAME_LENGTH = 200;
    const fs::path name(std::string(NAME_LENGTH, 'd'));
    {
        const test_utils::CurrentPathGuard guard;
        fs::current_path("work");
        for (int depth = 0; depth < DEPTH_BEYOND_PATH_LIMIT; ++depth) {
            fs::create_directory(name);
            fs::current_path(name);
        }
    }
    expect_refused({"work"}, "Cannot scan work");
}
