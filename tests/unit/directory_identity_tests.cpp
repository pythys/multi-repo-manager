#include "test_utils.hpp"
#include "util/directory_identity.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
bool same_ignoring_case(const fs::path &lhs, const fs::path &rhs) {
    return std::ranges::equal(
        lhs.string(),
        rhs.string(),
        [](unsigned char a, unsigned char b) {
            return std::tolower(a) == std::tolower(b);
        });
}

bool never_same(
    [[maybe_unused]] const fs::path &lhs,
    [[maybe_unused]] const fs::path &rhs) {
    return false;
}
} // namespace

TEST(DirectoryIdentityTests, SpellingsOfOneDirectoryShareAnIdentity) {
    DirectoryIdentities identities(same_ignoring_case);
    EXPECT_EQ("/disk/Work/App", identities.identify("/disk/Work/App"));
    EXPECT_EQ("/disk/Work/App", identities.identify("/disk/work/app"));
    EXPECT_EQ("/disk/Work/App", identities.identify("/disk/work/App/"));
    EXPECT_EQ("/disk/Work/App/lib", identities.identify("/disk/WORK/app/lib"));
    EXPECT_EQ("/disk/Work/other", identities.identify("/disk/work/other"));
    EXPECT_EQ(
        (std::vector<std::string>{"/disk/Work/App", "/disk/Work", "/disk"}),
        identities.lineage("/DISK/WORK/APP"));
}

TEST(DirectoryIdentityTests, MissingPathsAreTheirResolvedSpelling) {
    DirectoryIdentities identities(never_same);
    EXPECT_EQ("/disk/App", identities.identify("/disk/App"));
    EXPECT_EQ("/disk/app", identities.identify("/disk/x/../app"));
}

TEST(DirectoryIdentityTests, AliasesMeetAndMissingTailsFollowTheirParent) {
    const test_utils::ScopedTempCwd scratch;
    fs::create_directories("work/app");
    fs::create_directory_symlink("work", "alias");

    DirectoryIdentities identities;
    EXPECT_EQ(
        identities.identify("work/app"),
        identities.identify("alias/app"));
    EXPECT_EQ(
        identities.identify("work/new"),
        identities.identify("alias/new"));
    EXPECT_NE(identities.identify("work/app"), identities.identify("work/new"));

    EXPECT_TRUE(is_same_directory("work/app", "alias/app"));
    EXPECT_FALSE(is_same_directory("work/new", "alias/new"));
    EXPECT_TRUE(may_be_same_directory("work/app", "alias/app"));
    EXPECT_FALSE(may_be_same_directory("work", "work/app"));
    EXPECT_FALSE(may_be_same_directory("work/app", "work/new"));
}

TEST(DirectoryIdentityTests, AnUnreadablePathMayBeTheSameDirectory) {
    const test_utils::ScopedTempCwd scratch;
    fs::create_directories("work/app");
    fs::create_directory("other");
    fs::create_directory_symlink("loop", "loop");

    EXPECT_FALSE(is_same_directory("loop", "other"));
    EXPECT_TRUE(may_be_same_directory("loop", "other"));
}

TEST(DirectoryIdentityTests, AClosedDirectoryIsSpelledBelowItsParent) {
    const test_utils::ScopedTempCwd scratch;
    fs::create_directories("work/vault/web");
    fs::create_directory_symlink("work", "alias");
    const test_utils::RestrictedPath blocked("work/vault", fs::perms::none);

    DirectoryIdentities identities;
    EXPECT_EQ(
        identities.identify("work/vault") + "/web",
        identities.identify_or_spell("alias/vault/web/"));
}
