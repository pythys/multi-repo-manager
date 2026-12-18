#include "util/runtime.hpp"
#include <gtest/gtest.h>
#include <optional>

TEST(RuntimeTests, GetHomeDirectoryReturnsPathOrNullopt) {
    const auto home = get_home_directory();
    if (home) {
        EXPECT_FALSE(home->empty());
    }
}

TEST(RuntimeTests, ColorNeedsATerminalAndNoOptOut) {
    EXPECT_TRUE(color_allowed(true, std::nullopt, "xterm"));
    EXPECT_TRUE(color_allowed(true, std::nullopt, std::nullopt));
    EXPECT_TRUE(color_allowed(true, "", "xterm"));
    EXPECT_FALSE(color_allowed(false, std::nullopt, "xterm"));
    EXPECT_FALSE(color_allowed(true, "1", "xterm"));
    EXPECT_FALSE(color_allowed(true, std::nullopt, "dumb"));
}
