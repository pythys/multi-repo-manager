#include "test_utils.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <gtest/gtest.h>

namespace fs = std::filesystem;

TEST(GitManagerNetworkTests, CloneFromGitHubOverHttps) {
    const test_utils::TempDir temp;
    const fs::path clone = temp.path() / "hello";
    EXPECT_NO_THROW(
        GitManager::clone(
            "https://github.com/octocat/Hello-World",
            clone.string()));
    EXPECT_TRUE(fs::exists(clone / "README"));
}
