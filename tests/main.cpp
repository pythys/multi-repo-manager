#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <exception>
#include <git2.h>
#include <gtest/gtest.h>
#include <iostream>
#include <stdexcept>

namespace {
void read_git_config_only_from(const test_utils::fs::path &directory) {
    for (const int level : {
             GIT_CONFIG_LEVEL_PROGRAMDATA,
             GIT_CONFIG_LEVEL_SYSTEM,
             GIT_CONFIG_LEVEL_XDG,
             GIT_CONFIG_LEVEL_GLOBAL,
         }) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
        const int error = git_libgit2_opts(
            GIT_OPT_SET_SEARCH_PATH,
            level,
            directory.string().c_str());
        if (error != 0) {
            throw std::runtime_error("Failed to isolate the git config");
        }
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        testing::InitGoogleTest(&argc, argv);
        const GitGuard git_guard;
        const test_utils::TempDir git_config("mrm-git-config");
        read_git_config_only_from(git_config.path());
        return RUN_ALL_TESTS();
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
