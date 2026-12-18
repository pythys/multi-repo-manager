#include "presentation/config_diff.hpp"
#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <vector>

namespace {
const GitGuard git_guard;
using test_utils::contains;

std::string scenario(const std::string &name) {
    return test_utils::read_scenario("diff", name);
}

std::string render(
    const std::string &before,
    const std::string &after,
    DiffStyle style = DiffStyle::PLAIN) {
    return render_config_diff("mrm.yml", before, after, style);
}

std::vector<std::string>
headings(const std::string &before, const std::string &after) {
    std::vector<std::string> found;
    std::istringstream lines(render(before, after));
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with("@@ ")) {
            found.push_back(line.substr(line.find(" @@") + 3));
        }
    }
    return found;
}

using Headings = std::vector<std::string>;
} // namespace

TEST(ConfigDiffTests, IdenticalTextsRenderNothing) {
    const std::string config = scenario("base.yml");
    ASSERT_FALSE(config.empty());
    EXPECT_EQ("", render(config, config));
    EXPECT_EQ("", render(config, config, DiffStyle::COLOR));
}

TEST(ConfigDiffTests, RendersUnifiedDiffWithRepoHeadings) {
    EXPECT_EQ(
        scenario("two_urls_changed.diff"),
        render(scenario("base.yml"), scenario("two_urls_changed.yml")));
}

TEST(ConfigDiffTests, RemovedRepoIsNamedRatherThanThePrecedingRepo) {
    const std::string base = scenario("base.yml");
    EXPECT_EQ(
        Headings{" work/app"},
        headings(base, scenario("app_removed.yml")));
    EXPECT_EQ(
        Headings{" work/web"},
        headings(base, scenario("last_repo_removed.yml")));
}

TEST(ConfigDiffTests, AddedRepoIsNamedFromTheNewSide) {
    const std::string base = scenario("base.yml");
    EXPECT_EQ(
        Headings{" work/app"},
        headings(scenario("app_removed.yml"), base));
    EXPECT_EQ(
        Headings{" work/web"},
        headings(scenario("last_repo_removed.yml"), base));
}

TEST(ConfigDiffTests, ChangeInTreeOutsideAnyRepoIsHeadedByRoot) {
    const std::string base = scenario("base.yml");
    EXPECT_EQ(
        Headings{" tools"},
        headings(base, scenario("tools_removed.yml")));
    EXPECT_EQ(Headings{" tools"}, headings(base, scenario("root_renamed.yml")));
}

TEST(ConfigDiffTests, CommentsBelongToNoRepo) {
    const Headings expected{" work", ""};
    EXPECT_EQ(
        expected,
        headings(scenario("commented.yml"), scenario("base.yml")));
}

TEST(ConfigDiffTests, HandWrittenLayoutsAreLocatedByStructure) {
    EXPECT_EQ(
        Headings{""},
        headings(scenario("hand_written.yml"), scenario("workspace.yml")));
    EXPECT_EQ(
        Headings{" work/app"},
        headings(
            scenario("hand_written.yml"),
            scenario("hand_written_app_changed.yml")));
    EXPECT_EQ(
        Headings{" work"},
        headings(
            scenario("hand_written.yml"),
            scenario("hand_written_root_changed.yml")));
}

TEST(ConfigDiffTests, MissingFinalNewlineIsMarked) {
    const std::string base = scenario("base.yml");
    const std::string truncated = base.substr(0, base.size() - 1);
    EXPECT_TRUE(render(truncated, base)
                    .ends_with(
                        "-            is_current: true\n"
                        "\\ No newline at end of file\n"
                        "+            is_current: true\n"));
}

TEST(ConfigDiffTests, ColoursLinesLikeGit) {
    const std::string patch = render(
        scenario("base.yml"),
        scenario("two_urls_changed.yml"),
        DiffStyle::COLOR);
    EXPECT_TRUE(patch.starts_with(
        "\x1b[1m--- a/mrm.yml\x1b[m\n"
        "\x1b[1m+++ b/mrm.yml\x1b[m\n"
        "\x1b[36m@@ -4,7 +4,7 @@\x1b[m work/api\n"
        "       - name: api\n"));
    EXPECT_TRUE(contains(
        patch,
        "\x1b[31m-            url: https://example.com/api.git\x1b[m\n"
        "\x1b[32m+            url: https://example.com/new-api.git\x1b[m\n"));
}
