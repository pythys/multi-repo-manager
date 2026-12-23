#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using test_utils::contains;
using test_utils::read_file;
using test_utils::run_cli;

const GitGuard git_guard;

class InitTests : public testing::Test {
  private:
    test_utils::ScopedTempCwd scratch_{"mrm-init"};
};
} // namespace

TEST_F(InitTests, CreatesAWorkspaceThatIsReadyToUse) {
    const auto [exit_code, output] = run_cli({"mrm", "init"});

    ASSERT_EQ(0, exit_code);
    EXPECT_TRUE(output.starts_with(
        "Initialized mrm workspace in " + fs::current_path().string() + "\n"))
        << output;
    EXPECT_TRUE(fs::is_directory("r"));
    EXPECT_EQ("ref: refs/heads/master\n", read_file(".git/HEAD"));
    EXPECT_EQ("No repositories found.\n", run_cli({"mrm", "list"}).output);

    test_utils::create_repo("r/app", {{"file.txt", "content\n"}});
    EXPECT_EQ(
        (std::vector<std::string>{
            "New file: .gitignore",
            "New file: README.md",
            "New file: mrm.yml",
        }),
        GitManager::get_status(".").messages);
}

TEST_F(InitTests, CustomReposPathIsUsedInAllFiles) {
    ASSERT_EQ(
        0,
        run_cli({"mrm", "init", "--repos-path", "custom-repos"}).exit_code);

    EXPECT_TRUE(fs::is_directory("custom-repos"));
    EXPECT_FALSE(fs::exists("r"));
    for (const char *file : {"README.md", "mrm.yml"}) {
        const std::string content = read_file(file);
        EXPECT_TRUE(contains(content, "mrm find custom-repos --save")) << file;
        EXPECT_FALSE(contains(content, "{repos_path}")) << file;
    }
    EXPECT_EQ("# mrm repositories\ncustom-repos/\n", read_file(".gitignore"));
}

TEST_F(InitTests, AnySpellingOfTheReposPathIsIgnoredByGit) {
    for (const std::string path : {"repos/", "./repos", "repos//"}) {
        const test_utils::ScopedTempCwd workspace("mrm-init");
        const auto [exit_code, output] =
            run_cli({"mrm", "init", "--repos-path", path});

        ASSERT_EQ(0, exit_code) << path;
        EXPECT_FALSE(contains(output, "repos//")) << path;
        EXPECT_EQ("# mrm repositories\nrepos/\n", read_file(".gitignore"));
    }
}

TEST_F(InitTests, ADirectoryThatIsNotEmptyIsLeftAlone) {
    for (const char *file : {".hidden", "README.md"}) {
        test_utils::write_file(file, "mine\n");

        test_utils::StderrCapture errors;
        const auto [exit_code, output] = run_cli({"mrm", "init"});

        EXPECT_EQ(1, exit_code);
        EXPECT_EQ("", output);
        EXPECT_TRUE(contains(errors.finish(), "Directory is not empty"));
        EXPECT_EQ("mine\n", read_file(file));
        fs::remove(file);
        EXPECT_TRUE(fs::is_empty(".")) << file;
    }
}
