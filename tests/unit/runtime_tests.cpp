#include "util/runtime.hpp"
#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>
#include <optional>
#include <string>

#ifndef _WIN32
namespace {
void set_home(const std::string &home) {
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    ASSERT_EQ(0, setenv("HOME", home.c_str(), 1));
}

class HomeDirectoryTests : public testing::Test {
  protected:
    void TearDown() override {
        set_home(original_.value_or(""));
    }

  private:
    std::optional<std::string> original_ = get_env("HOME");
};
} // namespace

TEST_F(HomeDirectoryTests, FollowsTheEnvironment) {
    set_home("/home/someone");
    EXPECT_EQ(std::filesystem::path("/home/someone"), get_home_directory());
    set_home("");
    EXPECT_EQ(std::nullopt, get_home_directory());
}
#endif

TEST(RuntimeTests, ColorNeedsATerminalAndNoOptOut) {
    EXPECT_TRUE(color_allowed(true, std::nullopt, "xterm"));
    EXPECT_TRUE(color_allowed(true, std::nullopt, std::nullopt));
    EXPECT_TRUE(color_allowed(true, "", "xterm"));
    EXPECT_FALSE(color_allowed(false, std::nullopt, "xterm"));
    EXPECT_FALSE(color_allowed(true, "1", "xterm"));
    EXPECT_FALSE(color_allowed(true, std::nullopt, "dumb"));
}
