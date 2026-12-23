#include "core/nesting.hpp"
#include <gtest/gtest.h>
#include <optional>
#include <set>
#include <string>

namespace {
const std::set<std::string> NAMES = {
    ".",
    "app",
    "app-old/lib",
    "app/plugins/auth",
    "app/plugins/auth/vendor/deep",
};
const std::set<std::string> PATHS = {"/", "/disk/app", "/disk/app/lib"};
} // namespace

TEST(NestingTests, TheClosestRepoEnclosesAnother) {
    EXPECT_EQ(
        "app/plugins/auth",
        find_enclosing(NAMES, "app/plugins/auth/vendor/deep"));
    EXPECT_EQ("app", find_enclosing(NAMES, "app/plugins/auth"));
    EXPECT_EQ("app", find_enclosing(NAMES, "app/undeclared"));
    EXPECT_EQ("/disk/app/lib", find_enclosing(PATHS, "/disk/app/lib/a/b"));
}

TEST(NestingTests, TheRootRepoEnclosesWhateverNoOtherDoes) {
    EXPECT_EQ(".", find_enclosing(NAMES, "app"));
    EXPECT_EQ(".", find_enclosing(NAMES, "app-old/lib"));
    EXPECT_EQ("/", find_enclosing(PATHS, "/disk/app"));
    EXPECT_EQ(std::nullopt, find_enclosing({"app"}, "app-old/lib"));
    EXPECT_EQ(std::nullopt, find_enclosing({"/disk/app"}, "/disk/app-old"));
}

TEST(NestingTests, NoRepoEnclosesItself) {
    EXPECT_EQ(std::nullopt, find_enclosing(NAMES, "."));
    EXPECT_EQ(std::nullopt, find_enclosing(PATHS, "/"));
    EXPECT_EQ(std::nullopt, find_enclosing({"app"}, "app"));
}

TEST(NestingTests, DepthCountsTheEnclosingReposBelowTheRoot) {
    EXPECT_EQ(0, repo_depth(NAMES, "."));
    EXPECT_EQ(1, repo_depth(NAMES, "app"));
    EXPECT_EQ(1, repo_depth(NAMES, "app-old/lib"));
    EXPECT_EQ(2, repo_depth(NAMES, "app/plugins/auth"));
    EXPECT_EQ(3, repo_depth(NAMES, "app/plugins/auth/vendor/deep"));
    EXPECT_EQ(0, repo_depth({}, "."));
    EXPECT_EQ(1, repo_depth({}, "app/plugins/auth"));
}
