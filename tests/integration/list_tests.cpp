#include "test_utils.hpp"
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
class ListTests : public testing::Test {
  protected:
    static std::string list(const std::vector<std::string> &options = {}) {
        std::vector<std::string> args = {
            "mrm",
            "list",
            "--config",
            test_utils::install_scenario("list", "workspace.yml"),
        };
        args.insert(args.end(), options.begin(), options.end());
        return printed(args);
    }

    static std::string printed(const std::vector<std::string> &args) {
        const auto [exit_code, output] = test_utils::run_cli(args);
        EXPECT_EQ(0, exit_code);
        return output;
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-list"};
};

const std::string TABLE =
    "ROOT    NAME              REMOTES  BRANCHES  CURRENT\n"
    "----------------------------------------------------\n"
    "client  api                     2         2  dev    \n"
    "client  api/plugins/auth        0         0         \n"
    "fork    app                     1         1         \n";

const std::string SUMMARY = "ROOT    REPOS\n"
                            "-------------\n"
                            "client      2\n"
                            "fork        1\n"
                            "-------------\n"
                            "TOTAL       3\n";
} // namespace

TEST_F(ListTests, TableShowsWhatTheConfigDeclares) {
    EXPECT_EQ("mrm list\n" + TABLE, list());
    EXPECT_EQ(TABLE, list({"--quiet"}));
}

TEST_F(ListTests, SummaryCountsTheReposOfEachTree) {
    EXPECT_EQ("mrm list\n" + SUMMARY, list({"--summary"}));
    EXPECT_EQ(SUMMARY, list({"--summary", "--quiet"}));
}

TEST_F(ListTests, FiltersSelectRepos) {
    const std::string fork = "ROOT  NAME  REMOTES  BRANCHES  CURRENT\n"
                             "--------------------------------------\n"
                             "fork  app         1         1         \n";
    EXPECT_EQ(fork, list({"--quiet", "--root", "f*"}));
    EXPECT_EQ(fork, list({"--quiet", "--name", "app"}));

    const std::string nested =
        "ROOT    NAME              REMOTES  BRANCHES  CURRENT\n"
        "----------------------------------------------------\n"
        "client  api/plugins/auth        0         0         \n";
    EXPECT_EQ(nested, list({"--quiet", "--name", "*auth"}));
    EXPECT_EQ(nested, list({"--quiet", "--mindepth", "2"}));

    EXPECT_EQ(
        "ROOT    REPOS\n"
        "-------------\n"
        "client      1\n"
        "fork        1\n"
        "-------------\n"
        "TOTAL       2\n",
        list({"--quiet", "--summary", "--maxdepth", "1"}));
}

TEST_F(ListTests, FindShowsWhatIsOnDisk) {
    test_utils::create_repo("origin");
    GitManager::clone("origin", "work/app");
    test_utils::create_branch("work/app", "untracked");
    EXPECT_EQ(
        "ROOT  NAME  REMOTES  BRANCHES  CURRENT\n"
        "--------------------------------------\n"
        "work  app         1         1  master \n",
        printed({"mrm", "list", "--quiet", "--find", "work"}));
}

TEST_F(ListTests, NothingToListIsNoError) {
    const std::string no_repos = "No repositories found.\n";
    const std::string no_trees = "No trees found.\n";
    EXPECT_EQ(no_repos, list({"--root", "absent"}));
    EXPECT_EQ(no_repos, list({"--name", "absent"}));
    EXPECT_EQ(no_trees, list({"--summary", "--root", "absent"}));

    const std::string empty =
        test_utils::install_scenario("config", "empty_trees.yml");
    EXPECT_EQ(no_repos, printed({"mrm", "list", "--config", empty}));
    EXPECT_EQ(
        no_trees,
        printed({"mrm", "list", "--summary", "--config", empty}));
}
