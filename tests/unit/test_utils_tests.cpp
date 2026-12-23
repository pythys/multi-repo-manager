#include "test_utils.hpp"
#include <filesystem>
#include <git2.h>
#include <gtest/gtest.h>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using test_utils::RestrictedPath;
using test_utils::StdoutCapture;
using test_utils::TempDir;

TEST(TestUtilsTests, GitConfigIsReadOnlyFromAnEmptyDirectory) {
    for (const int level : {
             GIT_CONFIG_LEVEL_PROGRAMDATA,
             GIT_CONFIG_LEVEL_SYSTEM,
             GIT_CONFIG_LEVEL_XDG,
             GIT_CONFIG_LEVEL_GLOBAL,
         }) {
        git_buf path = GIT_BUF_INIT;
        ASSERT_EQ(
            0,
            git_libgit2_opts( // NOLINT(cppcoreguidelines-pro-type-vararg)
                GIT_OPT_GET_SEARCH_PATH,
                level,
                &path));
        const fs::path directory(path.ptr);
        git_buf_dispose(&path);
        ASSERT_TRUE(fs::is_directory(directory)) << directory;
        EXPECT_TRUE(fs::is_empty(directory)) << directory;
    }
}

TEST(TestUtilsTests, CaptureEndsWhenTheCapturedCodeThrows) {
    EXPECT_THROW(
        {
            const StdoutCapture abandoned;
            std::cout << "lost\n";
            throw std::runtime_error("boom");
        },
        std::runtime_error);

    StdoutCapture capture;
    std::cout << "kept\n";
    EXPECT_EQ("kept\n", capture.finish());
}

TEST(TestUtilsTests, RestrictedPathRestoresTheOriginalPermissions) {
    const TempDir temp;
    const fs::path file = temp.path() / "file.txt";
    test_utils::write_file(file, "content\n");
    const fs::perms original = fs::status(file).permissions();
    EXPECT_THROW(
        {
            const RestrictedPath blocked(file, fs::perms::none);
            throw std::runtime_error("boom");
        },
        std::runtime_error);
    EXPECT_EQ(original, fs::status(file).permissions());
}

TEST(TestUtilsTests, TempDirsAreNewAndRemoved) {
    fs::path path;
    {
        const TempDir first;
        const TempDir second;
        path = first.path();
        EXPECT_NE(path, second.path());
        EXPECT_TRUE(fs::is_empty(path));
    }
    EXPECT_FALSE(fs::exists(path));
}
