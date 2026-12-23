#include "test_utils.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using test_utils::contains;

using Args = std::vector<std::string>;

class CliTests : public testing::Test {
  protected:
    void SetUp() override {
        test_utils::create_repo("origin");
        test_utils::write_file(
            "mrm.yml",
            test_utils::read_scenario("config", "local_repo.yml"));
        ASSERT_EQ(0, run({"sync"}));
        test_utils::create_repo("repos/undeclared");
        test_utils::commit_files("origin", {{"incoming.txt", "incoming"}});
    }

    static int run(Args args) {
        args.insert(args.begin(), "mrm");
        return test_utils::run_cli(args).exit_code;
    }

    static std::string rejection(const Args &args) {
        const auto before = test_utils::snapshot_repo(".");
        test_utils::StderrCapture capture;
        const int exit_code = run(args);
        std::string error = capture.finish();
        EXPECT_NE(0, exit_code) << testing::PrintToString(args);
        EXPECT_TRUE(before == test_utils::snapshot_repo("."))
            << testing::PrintToString(args);
        return error;
    }

    static Args with(Args args, const Args &options) {
        args.insert(args.end(), options.begin(), options.end());
        return args;
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-cli"};
};
} // namespace

TEST_F(CliTests, ASecondCommandIsRejected) {
    const std::vector<Args> commands = {
        {"list", "status"},
        {"ls", "st"},
        {"list", "list"},
        {"update", "list"},
        {"list", "update"},
        {"sync", "--prune", "status"},
        {"exec", "--command", "git init ran", "list"},
    };
    for (const Args &args : commands) {
        EXPECT_TRUE(contains(rejection(args), args.back()))
            << testing::PrintToString(args);
    }
}

TEST_F(CliTests, AMissingCommandIsRejected) {
    EXPECT_NE("", rejection({"--"}));
}

TEST_F(CliTests, AnUnknownCommandIsNamed) {
    EXPECT_TRUE(contains(rejection({"stauts"}), "stauts"));
}

TEST_F(CliTests, NoArgumentsPrintHelp) {
    const auto [exit_code, output] = test_utils::run_cli({"mrm"});
    EXPECT_EQ(0, exit_code);
    EXPECT_TRUE(contains(output, "remotesync"));
}

TEST_F(CliTests, NegativeJobsAndTimeoutsAreRejected) {
    const Args remotesync = {
        "remotesync",
        "--source",
        "origin",
        "--target",
        "origin",
        "--branch",
        "master",
    };
    const std::vector<Args> concurrent = {
        {"sync", "--prune"},
        {"status"},
        {"update"},
        remotesync,
        {"exec", "--command", "git init ran"},
    };
    const std::vector<Args> networked = {
        {"sync", "--prune"},
        {"update"},
        remotesync,
    };
    for (const Args &command : concurrent) {
        for (const Args &jobs : {
                 Args{"--jobs", "-1"},
                 Args{"--jobs=-1"},
                 Args{"-j", "-8"},
             }) {
            EXPECT_TRUE(contains(rejection(with(command, jobs)), "--jobs"))
                << command.front();
        }
    }
    for (const Args &command : networked) {
        for (const Args &timeout : {
                 Args{"--timeout", "-1"},
                 Args{"--timeout=-1"},
                 Args{"-T", "-8"},
             }) {
            EXPECT_TRUE(
                contains(rejection(with(command, timeout)), "--timeout"))
                << command.front();
        }
    }
}

TEST_F(CliTests, ZeroJobsAndTimeoutKeepTheirMeaning) {
    EXPECT_EQ(0, run({"update", "--jobs", "0", "--timeout", "0"}));
    EXPECT_TRUE(fs::exists("repos/app/incoming.txt"));
    EXPECT_EQ(0, run({"sync", "--prune", "--jobs", "0", "--timeout", "0"}));
    EXPECT_FALSE(fs::exists("repos/undeclared"));
}

TEST_F(CliTests, ConfigAndFindExcludeEachOther) {
    const std::vector<Args> commands = {
        {"list"},
        {"status"},
        {"update"},
        {
            "remotesync",
            "--source",
            "origin",
            "--target",
            "origin",
            "--branch",
            "master",
        },
        {"exec", "--command", "git init ran"},
    };
    for (const Args &command : commands) {
        for (const Args &sources : {
                 Args{"--config", "mrm.yml", "--find", "repos"},
                 Args{"-f", "repos", "-c", "mrm.yml"},
             }) {
            const std::string error = rejection(with(command, sources));
            EXPECT_TRUE(contains(error, "--config")) << command.front();
            EXPECT_TRUE(contains(error, "--find")) << command.front();
        }
    }
}

TEST_F(CliTests, OmittedConfigDefaultsToTheWorkspaceConfig) {
    EXPECT_EQ(0, run({"exec", "--command", "git init ran"}));
    EXPECT_TRUE(fs::exists("repos/app/ran"));
    EXPECT_FALSE(fs::exists("repos/undeclared/ran"));
}

TEST_F(CliTests, FindNeedsNoConfig) {
    fs::remove("mrm.yml");
    EXPECT_EQ(0, run({"exec", "--find", "repos", "--command", "git init ran"}));
    EXPECT_TRUE(fs::exists("repos/app/ran"));
    EXPECT_TRUE(fs::exists("repos/undeclared/ran"));
}

TEST_F(CliTests, SyncRejectsFind) {
    EXPECT_TRUE(
        contains(rejection({"sync", "--prune", "--find", "repos"}), "--find"));
}

TEST_F(CliTests, ListAnnouncesNoRepos) {
    test_utils::StderrCapture progress;
    const auto [exit_code, output] = test_utils::run_cli({"mrm", "list"});

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("", progress.finish());
    EXPECT_TRUE(output.starts_with("mrm list\n")) << output;
}
