#include "core/run_state.hpp"
#include "core/tree.hpp"
#include "presentation/report.hpp"
#include "test_utils.hpp"
#include "util/runtime.hpp"
#include <algorithm>
#include <cstddef>
#include <ftxui/screen/terminal.hpp>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
using test_utils::StdoutCapture;

class ReportTests : public testing::Test {
  protected:
    void SetUp() override {
        ftxui::Terminal::SetColorSupport(ftxui::Terminal::Color::Palette16);
    }

    void TearDown() override {
        ftxui::Terminal::SetColorSupport(saved_);
    }

  private:
    ftxui::Terminal::Color saved_ = ftxui::Terminal::ColorSupport();
};

Repo make_repo(const std::string &name, const std::string &current) {
    return {
        .name = name,
        .remotes = {{.name = "origin", .url = "https://example.com/repo.git"}},
        .branches =
            {
                {.name = current, .remote = "origin", .is_current = true},
                {.name = "other", .remote = "origin", .is_current = false},
            },
    };
}

std::vector<Tree> make_trees() {
    return {
        {
            .root = "fork",
            .repos = {make_repo("app", "master"), make_repo("library", "dev")},
        },
        {.root = "empty-root", .repos = {}},
    };
}

std::vector<TreeRun> make_runs() {
    return {
        {
            .root = "fork",
            .repos =
                {
                    {
                        .name = "app",
                        .phase = RepoPhase::FAILED,
                        .messages =
                            {
                                {
                                    .text = "some output",
                                    .level = MessageLevel::OUTPUT,
                                },
                                {
                                    .text = "some error",
                                    .level = MessageLevel::ERROR,
                                },
                            },
                    },
                    {
                        .name = "library",
                        .phase = RepoPhase::SUCCEEDED,
                        .messages = {},
                    },
                },
        },
        {.root = "vendor", .repos = {}},
    };
}

std::string list_output(
    const std::vector<Tree> &trees,
    ListFormat format,
    OutputMode mode,
    OutputStyle style = OutputStyle::FULL) {
    StdoutCapture captured;
    print_list_report(trees, format, mode, style);
    return captured.finish();
}

std::string progress_output(const std::vector<TreeRun> &runs, OutputMode mode) {
    StdoutCapture captured;
    print_report(build_progress_report(runs, mode), mode);
    return captured.finish();
}

void expect_in_order(
    const std::string &output,
    const std::vector<std::string> &parts) {
    std::size_t position = 0;
    for (const auto &part : parts) {
        const std::size_t found = output.find(part, position);
        ASSERT_NE(std::string::npos, found) << part << "\nin\n" << output;
        position = found + part.size();
    }
}

constexpr const char *TABLE =
    "ROOT        NAME     REMOTES  BRANCHES  CURRENT\n"
    "-----------------------------------------------\n"
    "fork        app            1         2  master \n"
    "fork        library        1         2  dev    \n";
} // namespace

TEST_F(ReportTests, PlainTableAlignsColumnsUnderTitle) {
    EXPECT_EQ(
        std::string("mrm list\n") + TABLE,
        list_output(make_trees(), ListFormat::TABLE, OutputMode::TEXT));
}

TEST_F(ReportTests, QuietTableIsPlainAndHasNoTitleInTerminal) {
    EXPECT_EQ(
        TABLE,
        list_output(
            make_trees(),
            ListFormat::TABLE,
            OutputMode::TUI,
            OutputStyle::QUIET));
}

TEST_F(ReportTests, PlainSummaryKeepsTotalOutOfColumnWidth) {
    EXPECT_EQ(
        "mrm list\n"
        "ROOT  REPOS\n"
        "-----------\n"
        "v         1\n"
        "-----------\n"
        "TOTAL      1\n",
        list_output(
            {{.root = "v", .repos = {make_repo("app", "master")}}},
            ListFormat::SUMMARY,
            OutputMode::TEXT));
}

TEST_F(ReportTests, QuietSummaryIsPlainAndHasNoTitleInTerminal) {
    EXPECT_EQ(
        "ROOT        REPOS\n"
        "-----------------\n"
        "fork            2\n"
        "empty-root      0\n"
        "-----------------\n"
        "TOTAL           2\n",
        list_output(
            make_trees(),
            ListFormat::SUMMARY,
            OutputMode::TUI,
            OutputStyle::QUIET));
}

TEST_F(ReportTests, TerminalTableIsColouredWithoutInteractiveScreen) {
    const std::string output =
        list_output(make_trees(), ListFormat::TABLE, OutputMode::TUI);

    expect_in_order(
        output,
        {
            "\x1b[1mmrm│list",
            "───┴───",
            "\x1b[1m\x1b[97m\x1b[49mROOT      \x1b[22m  \x1b[1mNAME",
            "-----------------------------------------------",
            "\x1b[36m\x1b[49mfork      \x1b[39m\x1b[49m  app            1",
            "\x1b[33m\x1b[49mmaster ",
            "\x1b[33m\x1b[49mdev    ",
        });
    EXPECT_EQ(std::string::npos, output.find("\x1b[?"));
}

TEST_F(ReportTests, TerminalSummaryIsColouredWithoutInteractiveScreen) {
    const std::string output =
        list_output(make_trees(), ListFormat::SUMMARY, OutputMode::TUI);

    expect_in_order(
        output,
        {
            "\x1b[1mmrm│list summary",
            "───┴───",
            "\x1b[1m\x1b[97m\x1b[49mROOT",
            "\x1b[36m\x1b[49mfork      \x1b[39m\x1b[49m      2",
            "\x1b[1mTOTAL     \x1b[22m  \x1b[1m    2",
        });
    EXPECT_EQ(std::string::npos, output.find("\x1b[?"));
}

TEST_F(ReportTests, PlainProgressSeparatesTreesWithBlankLines) {
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "fork\n"
        "[FAILED] fork/app\n"
        "  - some output\n"
        "  - some error\n"
        "[SUCCEEDED] fork/library\n"
        "\n"
        "vendor\n",
        progress_output(make_runs(), OutputMode::TEXT));
}

TEST_F(ReportTests, TerminalProgressColoursPhasesAndMessages) {
    expect_in_order(
        progress_output(make_runs(), OutputMode::TUI),
        {
            "\x1b[1mmrm│live status",
            "───┴───",
            "\x1b[1mfork ",
            "\x1b[31m\x1b[49mFAILED\x1b[39m\x1b[49m│fork/app",
            "\x1b[97m\x1b[49m  some output",
            "\x1b[31m\x1b[49m  some error",
            "\x1b[32m\x1b[49mSUCCEEDED\x1b[39m\x1b[49m│fork/library",
            "\x1b[1mvendor ",
        });
}

TEST_F(ReportTests, TerminalProgressEndsEachTreeWithBlankLine) {
    constexpr int LINES = 10;
    EXPECT_EQ(
        LINES,
        std::ranges::count(
            progress_output(make_runs(), OutputMode::TUI),
            '\n'));
}

TEST_F(ReportTests, TerminalOutputLeavesThePromptOnALineOfItsOwn) {
    constexpr int MORE_THAN_ONE_SCREEN = 2500;
    auto runs = make_runs();
    runs[0].repos[0].messages.resize(
        MORE_THAN_ONE_SCREEN,
        runs[0].repos[0].messages[0]);
    for (const std::string &output : {
             list_output(make_trees(), ListFormat::TABLE, OutputMode::TUI),
             list_output(make_trees(), ListFormat::SUMMARY, OutputMode::TUI),
             progress_output(runs, OutputMode::TUI),
         }) {
        EXPECT_TRUE(output.ends_with('\n'));
        EXPECT_FALSE(output.ends_with("\n\n"));
    }
}

TEST_F(ReportTests, TerminalProgressKeepsIndentOfTruncatedMessages) {
    constexpr std::size_t LONGER_THAN_TERMINAL = 2000;
    auto runs = make_runs();
    runs[0].repos[0].messages[0].text = std::string(LONGER_THAN_TERMINAL, 'x');
    expect_in_order(progress_output(runs, OutputMode::TUI), {"\x1b[49m  xxx"});
}

TEST_F(ReportTests, ProgressWithoutTreesHasOnlyTitle) {
    EXPECT_EQ("mrm report\n", progress_output({}, OutputMode::TEXT));
}
