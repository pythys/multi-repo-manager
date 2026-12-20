#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <gtest/gtest.h>

const GitGuard git_guard;

TEST(StatusTests, RootPassedTwiceIsReportedOnce) {
    const test_utils::ScopedTempCwd scratch("mrm-status-same-root");
    test_utils::create_repo("work/app");

    const auto [exit_code, output] =
        test_utils::run_cli({"mrm", "status", "--find", "work", "./work/"});

    EXPECT_EQ(0, exit_code);
    EXPECT_TRUE(test_utils::contains(output, "[SUCCEEDED] work/app\n"));
    EXPECT_FALSE(test_utils::contains(output, "QUEUED")) << output;
}
