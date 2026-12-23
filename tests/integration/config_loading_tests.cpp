#include "persistence/config.hpp"
#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
const GitGuard git_guard;
using test_utils::cli_error;
using test_utils::contains;
using test_utils::create_repo;
using test_utils::install_scenario;

std::vector<std::vector<std::string>>
config_commands(const std::string &config) {
    return {
        {"mrm", "sync", "--config", config},
        {"mrm", "list", "--config", config},
        {"mrm", "diff", "--config", config},
        {"mrm", "status", "--config", config},
        {"mrm", "update", "--config", config},
        {
            "mrm",
            "remotesync",
            "--config",
            config,
            "--source",
            "upstream",
            "--target",
            "origin",
            "--branch",
            "master",
        },
        {"mrm", "exec", "--config", config, "--command", "true"},
    };
}

class RelativeRootTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("origin");
    }

    const std::string &config() const {
        return config_;
    }

    std::string absolute(const std::string &path) const {
        return (fs::canonical(scratch_.path()) / path).string();
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-relative-roots"};
    std::string config_ =
        install_scenario("config", "local_repo.yml", "configs/team");
};
} // namespace

TEST(ConfigLoadingTests, EveryCommandRejectsAnInvalidConfig) {
    const test_utils::ScopedTempCwd scratch("mrm-invalid-config");
    for (const char *name : {"malformed_trees.yml", "missing_trees.yml"}) {
        const std::string config = install_scenario("config", name);
        for (const auto &args : config_commands(config)) {
            EXPECT_TRUE(contains(
                cli_error(args),
                "Invalid config file " + config + ": "))
                << args.at(1) << " " << name;
        }
    }
}

TEST(ConfigLoadingTests, EveryCommandAcceptsAnEmptyTreeList) {
    const test_utils::ScopedTempCwd scratch("mrm-empty-config");
    const std::string config = install_scenario("config", "empty_trees.yml");
    for (const auto &args : config_commands(config)) {
        EXPECT_EQ(0, test_utils::run_cli(args).exit_code) << args.at(1);
    }
}

TEST_F(RelativeRootTests, SyncClonesBesideTheConfig) {
    EXPECT_EQ(
        0,
        test_utils::run_cli({"mrm", "sync", "--config", config()}).exit_code);
    EXPECT_TRUE(GitManager::is_repo("configs/team/repos/app"));
    EXPECT_FALSE(fs::exists("repos"));
}

TEST_F(RelativeRootTests, SyncPrunesBesideTheConfig) {
    create_repo("configs/team/repos/undeclared");
    create_repo("repos/undeclared");
    EXPECT_EQ(
        0,
        test_utils::run_cli({"mrm", "sync", "-P", "--config", config()})
            .exit_code);
    EXPECT_FALSE(fs::exists("configs/team/repos/undeclared"));
    EXPECT_TRUE(fs::exists("repos/undeclared"));
}

TEST_F(RelativeRootTests, ExecSubstitutesAbsolutePaths) {
    create_repo("configs/team/repos/app");
    const auto [result, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--config",
        config(),
        "--command",
        "echo {root} {path}",
    });
    EXPECT_EQ(0, result);
    EXPECT_EQ(
        absolute("configs/team/repos") + " " +
            absolute("configs/team/repos/app") + "\n",
        output);
}

TEST_F(RelativeRootTests, ExecResolvesFindPathsFromTheCurrentDirectory) {
    create_repo("repos/app");
    const auto [result, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--find",
        "repos",
        "--root",
        "repos",
        "--command",
        "echo {root} {path}",
    });
    EXPECT_EQ(0, result);
    EXPECT_EQ(absolute("repos") + " " + absolute("repos/app") + "\n", output);
}

TEST_F(RelativeRootTests, RemoteConfigsResolveFromTheCurrentDirectory) {
    create_repo("repos/app");
    GitManager::init("infra", "master");
    install_scenario("config", "local_repo.yml", "infra/configs");
    test_utils::commit("infra", "add config");
    const auto [result, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--config",
        test_utils::file_url("infra") + "//configs/local_repo.yml",
        "--command",
        "echo {path}",
    });
    EXPECT_EQ(0, result);
    EXPECT_EQ(absolute("repos/app") + "\n", output);
}

class FindSaveTests : public testing::Test {
  protected:
    void SetUp() override {
        create_repo("work/app");
        fs::create_directories("configs/team");
    }

    static std::string
    saved_root(const std::string &path, const std::string &config) {
        EXPECT_EQ(
            0,
            test_utils::run_cli({"mrm", "find", path, "--save", config})
                .exit_code);
        const auto [result, patch] =
            test_utils::run_cli({"mrm", "diff", "--config", config});
        EXPECT_EQ(0, result);
        EXPECT_EQ("", patch);
        const std::vector<Tree> trees = get_config(config);
        EXPECT_EQ(1, trees.size());
        EXPECT_EQ(1, trees.at(0).repos.size());
        return trees.at(0).root;
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-find-save"};
};

TEST_F(FindSaveTests, RelativeRootsAreWrittenRelativeToTheSavedFile) {
    EXPECT_EQ("work", saved_root("work", "mrm.yml"));
    EXPECT_EQ("../../work", saved_root("./work/", "configs/team/mrm.yml"));
    EXPECT_EQ("../..", saved_root(".", "configs/team/mrm.yml"));
    EXPECT_EQ("app", saved_root("work/app", "work/mrm.yml"));
    EXPECT_EQ(".", saved_root("work", "work/mrm.yml"));
}

TEST_F(FindSaveTests, AbsoluteRootsStayAbsolute) {
    const std::string root = fs::absolute("work").string();
    EXPECT_EQ(root, saved_root(root, "configs/team/mrm.yml"));
}

TEST_F(FindSaveTests, SymbolicLinksAreFollowedOnlyInTheSaveDirectory) {
    fs::create_directory_symlink("configs/team", "shortcut");
    fs::create_directory_symlink("work", "alias");
    EXPECT_EQ("../../work", saved_root("work", "shortcut/mrm.yml"));
    EXPECT_EQ("alias", saved_root("alias", "mrm.yml"));
}

TEST_F(FindSaveTests, OutputWithoutSaveKeepsTheRootAsGiven) {
    const auto [result, output] =
        test_utils::run_cli({"mrm", "find", "./work/"});
    EXPECT_EQ(0, result);
    EXPECT_TRUE(output.starts_with("trees:\n  - root: work\n"));
}

TEST_F(FindSaveTests, UnwritableFileFails) {
    EXPECT_TRUE(contains(
        cli_error({"mrm", "find", "work", "--save", "missing/mrm.yml"}),
        "missing/mrm.yml"));
    if (fs::exists("/dev/full")) {
        EXPECT_TRUE(contains(
            cli_error({"mrm", "find", "work", "--save", "/dev/full"}),
            "/dev/full"));
    }
}
