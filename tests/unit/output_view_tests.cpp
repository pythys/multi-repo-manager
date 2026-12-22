#include "core/tracker.hpp"
#include "presentation/output_view.hpp"
#include <chrono>
#include <cstdlib>
#include <future>
#include <gtest/gtest.h>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <thread>

#if !defined(_WIN32) && !defined(_WIN64)
#include <array>
#include <poll.h>
#include <string_view>
#include <unistd.h>
#endif

namespace {
constexpr std::chrono::seconds kHangTimeout{20};
constexpr std::chrono::milliseconds kTerminalDelay{50};

class SlowTerminalBuffer final : public std::stringbuf {
  protected:
    int sync() override {
        std::this_thread::sleep_for(kTerminalDelay);
        return std::stringbuf::sync();
    }
};

#if !defined(_WIN32) && !defined(_WIN64)
class PipedStdin {
  public:
    PipedStdin() : saved_(dup(STDIN_FILENO)) {
        if (pipe(pipe_.data()) != 0 || dup2(pipe_[0], STDIN_FILENO) < 0) {
            throw std::runtime_error("cannot redirect stdin");
        }
    }

    ~PipedStdin() {
        if (saved_ >= 0) {
            dup2(saved_, STDIN_FILENO);
            close(saved_);
        }
        close(pipe_[0]);
        close(pipe_[1]);
    }

    PipedStdin(const PipedStdin &) = delete;
    PipedStdin &operator=(const PipedStdin &) = delete;

    void send(std::string_view input) const {
        if (write(pipe_[1], input.data(), input.size()) < 0) {
            throw std::runtime_error("cannot write to stdin");
        }
    }

    [[nodiscard]] bool has_unread_input() const {
        pollfd descriptor{.fd = pipe_[0], .events = POLLIN, .revents = 0};
        return poll(&descriptor, 1, 0) > 0;
    }

  private:
    int saved_;
    std::array<int, 2> pipe_{};
};

class ScrollingTerminalBuffer final : public std::stringbuf {
  public:
    explicit ScrollingTerminalBuffer(const PipedStdin &input)
        : input_(&input) {}

  protected:
    int sync() override {
        const std::string output = str();
        const std::string_view fresh =
            std::string_view(output).substr(processed_);
        processed_ = output.size();
        if (fresh.find("\x1b[?1003h") != std::string_view::npos) {
            tracking_mouse_ = true;
        }
        if (tracking_mouse_ &&
            fresh.find("\x1b[?1003l") != std::string_view::npos) {
            tracking_mouse_ = false;
            input_->send("\x1b[<65;38;13M\x1b[<65;38;13M");
        }
        if (fresh.find("\x1b[5n") != std::string_view::npos) {
            input_->send("\x1b[0n");
        }
        return std::stringbuf::sync();
    }

  private:
    const PipedStdin *input_;
    std::size_t processed_ = 0;
    bool tracking_mouse_ = false;
};
#endif

class CoutRedirect {
  public:
    explicit CoutRedirect(std::streambuf &buffer)
        : saved_(std::cout.rdbuf(&buffer)) {}

    ~CoutRedirect() {
        std::cout.rdbuf(saved_);
    }

    CoutRedirect(const CoutRedirect &) = delete;
    CoutRedirect &operator=(const CoutRedirect &) = delete;

  private:
    std::streambuf *saved_;
};

void stop_or_abort_on_hang(OutputView &view) {
    std::promise<void> stopped;
    auto finished = stopped.get_future();
    std::thread stopper([&] {
        view.stop();
        stopped.set_value();
    });
    if (finished.wait_for(kHangTimeout) == std::future_status::timeout) {
        std::cerr << "view did not stop\n";
        std::_Exit(EXIT_FAILURE);
    }
    stopper.join();
}

std::vector<Tree> make_test_trees() {
    return {
        Tree{
            .root = "/test/root",
            .repos =
                {
                    Repo{
                        .name = "test-repo",
                        .phase = RepoPhase::SUCCEEDED,
                        .remotes =
                            {
                                Remote{
                                    .name = "origin",
                                    .url = "https://example.com/repo.git",
                                },
                            },
                        .branches =
                            {
                                Branch{
                                    .name = "main",
                                    .remote = "origin",
                                    .is_current = true,
                                },
                                Branch{
                                    .name = "develop",
                                    .remote = "origin",
                                    .is_current = false,
                                },
                            },
                        .children = {},
                        .messages =
                            {
                                {
                                    .text = "Success",
                                    .level = MessageLevel::INFO,
                                },
                            },
                    },
                },
        },
    };
}

std::vector<Tree> make_quiet_test_trees() {
    return {
        Tree{
            .root = "/test/root",
            .repos =
                {
                    Repo{
                        .name = "test-repo",
                        .phase = RepoPhase::SUCCEEDED,
                        .remotes = {},
                        .branches = {},
                        .children = {},
                        .messages =
                            {
                                {
                                    .text = "info message",
                                    .level = MessageLevel::INFO,
                                },
                                {
                                    .text = "output line",
                                    .level = MessageLevel::OUTPUT,
                                },
                                {
                                    .text = "warning line",
                                    .level = MessageLevel::WARNING,
                                },
                                {
                                    .text = "error line",
                                    .level = MessageLevel::ERROR,
                                },
                            },
                    },
                },
        },
    };
}
} // namespace

TEST(OutputViewTests, CreateOutputViewProgressModeTUI) {
    Tracker tracker;
    auto view =
        create_output_view(OutputMode::TUI, DisplayFormat::PROGRESS, tracker);
    EXPECT_NE(nullptr, view);
}

TEST(OutputViewTests, CreateOutputViewProgressModeTEXT) {
    Tracker tracker;
    auto view =
        create_output_view(OutputMode::TEXT, DisplayFormat::PROGRESS, tracker);
    EXPECT_NE(nullptr, view);
}

TEST(OutputViewTests, CreateOutputViewTableModeTUI) {
    Tracker tracker;
    auto view =
        create_output_view(OutputMode::TUI, DisplayFormat::TABLE, tracker);
    EXPECT_NE(nullptr, view);
}

TEST(OutputViewTests, CreateOutputViewTableModeTEXT) {
    Tracker tracker;
    auto view =
        create_output_view(OutputMode::TEXT, DisplayFormat::TABLE, tracker);
    EXPECT_NE(nullptr, view);
}

TEST(OutputViewTests, TextViewTableFormatCanStart) {
    Tracker tracker;
    tracker.populate(make_test_trees());
    tracker.close();

    auto view =
        create_output_view(OutputMode::TEXT, DisplayFormat::TABLE, tracker);
    view->start();
    view->stop();
}

TEST(OutputViewTests, TextViewProgressFormatCanStart) {
    Tracker tracker;
    tracker.populate(make_test_trees());
    tracker.close();

    auto view =
        create_output_view(OutputMode::TEXT, DisplayFormat::PROGRESS, tracker);
    view->start();
    view->stop();
}

TEST(OutputViewTests, QuietProgressPrintsOnlyOutputAndDiagnostics) {
    Tracker tracker;
    tracker.populate(make_quiet_test_trees());
    tracker.close();

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    auto view = create_output_view(
        OutputMode::TEXT,
        DisplayFormat::PROGRESS,
        tracker,
        OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = testing::internal::GetCapturedStdout();
    const std::string diagnostics = testing::internal::GetCapturedStderr();

    EXPECT_EQ("output line\n", output);
    EXPECT_EQ(
        "/test/root/test-repo: warning line\n"
        "/test/root/test-repo: error line\n",
        diagnostics);
    EXPECT_EQ(std::string::npos, output.find("mrm report"));
    EXPECT_EQ(std::string::npos, output.find("SUCCEEDED"));
    EXPECT_EQ(std::string::npos, output.find("info message"));
}

TEST(OutputViewTests, QuietProgressForcesPlainTextInTuiMode) {
    Tracker tracker;
    tracker.populate(make_quiet_test_trees());
    tracker.close();

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    auto view = create_output_view(
        OutputMode::TUI,
        DisplayFormat::PROGRESS,
        tracker,
        OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = testing::internal::GetCapturedStdout();
    const std::string diagnostics = testing::internal::GetCapturedStderr();

    EXPECT_EQ("output line\n", output);
    EXPECT_EQ(
        "/test/root/test-repo: warning line\n"
        "/test/root/test-repo: error line\n",
        diagnostics);
}

TEST(OutputViewTests, QuietTableOmitsTitleAndKeepsRows) {
    Tracker tracker;
    tracker.populate(make_test_trees());
    tracker.close();

    testing::internal::CaptureStdout();
    auto view = create_output_view(
        OutputMode::TEXT,
        DisplayFormat::TABLE,
        tracker,
        OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_EQ(std::string::npos, output.find("mrm list"));
    EXPECT_NE(std::string::npos, output.find("ROOT"));
    EXPECT_NE(std::string::npos, output.find("test-repo"));
}

TEST(OutputViewTests, QuietSummaryOmitsTitleAndKeepsTotals) {
    Tracker tracker;
    tracker.populate(make_test_trees());
    tracker.close();

    testing::internal::CaptureStdout();
    auto view = create_output_view(
        OutputMode::TEXT,
        DisplayFormat::SUMMARY,
        tracker,
        OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = testing::internal::GetCapturedStdout();

    EXPECT_EQ(std::string::npos, output.find("mrm list"));
    EXPECT_NE(std::string::npos, output.find("/test/root"));
    EXPECT_NE(std::string::npos, output.find("TOTAL"));
}

TEST(OutputViewTests, TuiViewStopsWhenWorkFinishesBeforeLoopStarts) {
    Tracker tracker;
    tracker.populate(make_test_trees());

    SlowTerminalBuffer terminal;
    {
        const CoutRedirect redirect(terminal);
        auto view =
            create_output_view(OutputMode::TUI, DisplayFormat::TABLE, tracker);
        view->start();
        stop_or_abort_on_hang(*view);
    }

    EXPECT_NE(std::string::npos, terminal.str().find("test-repo"));
}

#if !defined(_WIN32) && !defined(_WIN64)
TEST(OutputViewTests, TuiViewConsumesMouseInputBeforeExit) {
    Tracker tracker;
    tracker.populate(make_test_trees());

    const PipedStdin input;
    ScrollingTerminalBuffer terminal(input);
    {
        const CoutRedirect redirect(terminal);
        auto view =
            create_output_view(OutputMode::TUI, DisplayFormat::TABLE, tracker);
        view->start();
        stop_or_abort_on_hang(*view);
    }

    EXPECT_NE(std::string::npos, terminal.str().find("\x1b[?1003l"));
    EXPECT_FALSE(input.has_unread_input());
}
#endif
