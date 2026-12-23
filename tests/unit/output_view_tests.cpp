#include "core/tracker.hpp"
#include "presentation/output_view.hpp"
#include "test_utils.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <future>
#include <gtest/gtest.h>
#include <iostream>
#include <new>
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
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
std::atomic<std::size_t> allocation_count = 0;
} // namespace

void *operator new(std::size_t size) {
    ++allocation_count;
    // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    if (void *memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc();
}

void operator delete(void *memory) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    std::free(memory);
}

void operator delete(void *memory, [[maybe_unused]] std::size_t size) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    std::free(memory);
}

namespace {
using test_utils::StderrCapture;
using test_utils::StdoutCapture;

constexpr std::chrono::seconds HANG_TIMEOUT{20};
constexpr std::chrono::milliseconds TERMINAL_DELAY{50};

class SlowTerminalBuffer final : public std::stringbuf {
  protected:
    int sync() override {
        std::this_thread::sleep_for(TERMINAL_DELAY);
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

#if !defined(_WIN32) && !defined(_WIN64)
class KeyPressingTerminalBuffer final : public std::stringbuf {
  public:
    explicit KeyPressingTerminalBuffer(const PipedStdin &input)
        : input_(&input) {}

    std::future<void> press_down(int frames) {
        auto drawn = drawn_.get_future();
        remaining_frames_ = frames;
        input_->send(ARROW_DOWN);
        return drawn;
    }

  protected:
    int sync() override {
        const std::string output = str();
        str("");
        if (output.find("\x1b[5n") != std::string::npos) {
            input_->send("\x1b[0n");
        }
        if (remaining_frames_ > 0) {
            if (--remaining_frames_ == 0) {
                drawn_.set_value();
            } else {
                input_->send(ARROW_DOWN);
            }
        }
        return 0;
    }

  private:
    static constexpr std::string_view ARROW_DOWN = "\x1b[B";
    const PipedStdin *input_;
    std::promise<void> drawn_;
    std::atomic<int> remaining_frames_ = 0;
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
    if (finished.wait_for(HANG_TIMEOUT) == std::future_status::timeout) {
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
                                    .name = "master",
                                    .remote = "origin",
                                    .is_current = true,
                                },
                                Branch{
                                    .name = "develop",
                                    .remote = "origin",
                                    .is_current = false,
                                },
                            },
                    },
                },
        },
    };
}

std::vector<Tree> make_nested_trees() {
    auto trees = make_test_trees();
    trees[0].repos.push_back({
        .name = "test-repo/child",
        .remotes = {},
        .branches = {},
    });
    trees.push_back({.root = "/other", .repos = {}});
    return trees;
}

void report_every_level(Tracker &tracker) {
    const auto report =
        [&](RepoPhase phase, const std::string &message, MessageLevel level) {
            tracker.set_phase("/test/root", "test-repo", phase, message, level);
        };
    report(RepoPhase::RUNNING, "info message", MessageLevel::INFO);
    report(RepoPhase::RUNNING, "output line", MessageLevel::OUTPUT);
    report(RepoPhase::RUNNING, "warning line", MessageLevel::WARNING);
    report(RepoPhase::FAILED, "error line", MessageLevel::ERROR);
}
} // namespace

TEST(OutputViewTests, OnlyAFullViewInATerminalTakesOverTheScreen) {
    const auto takes_over_screen = [](OutputMode mode, OutputStyle style) {
        Tracker tracker;
        tracker.populate(make_test_trees());
        std::stringbuf terminal;
        {
            const CoutRedirect redirect(terminal);
            auto view = create_output_view(mode, tracker, style);
            view->start();
            stop_or_abort_on_hang(*view);
        }
        return test_utils::contains(terminal.str(), "\x1b[?1049h");
    };
    EXPECT_TRUE(takes_over_screen(OutputMode::TUI, OutputStyle::FULL));
    EXPECT_FALSE(takes_over_screen(OutputMode::TUI, OutputStyle::QUIET));
    EXPECT_FALSE(takes_over_screen(OutputMode::TEXT, OutputStyle::FULL));
    EXPECT_FALSE(takes_over_screen(OutputMode::TEXT, OutputStyle::QUIET));
}

TEST(OutputViewTests, TextProgressReportsEveryRepoWithItsMessages) {
    Tracker tracker;
    tracker.populate(make_nested_trees());
    report_every_level(tracker);
    tracker.close();

    StdoutCapture captured_output;
    StderrCapture captured_diagnostics;
    auto view = create_output_view(OutputMode::TEXT, tracker);
    view->start();
    view->stop();
    view.reset();

    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "/test/root\n"
        "[FAILED] /test/root/test-repo\n"
        "  - info message\n"
        "  - output line\n"
        "  - warning line\n"
        "  - error line\n"
        "[QUEUED] /test/root/test-repo/child\n"
        "\n"
        "/other\n",
        captured_output.finish());
    EXPECT_EQ("", captured_diagnostics.finish());
}

TEST(OutputViewTests, QuietProgressPrintsOnlyOutputAndDiagnostics) {
    Tracker tracker;
    tracker.populate(make_nested_trees());
    report_every_level(tracker);
    tracker.close();

    StdoutCapture captured_output;
    StderrCapture captured_diagnostics;
    auto view =
        create_output_view(OutputMode::TEXT, tracker, OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = captured_output.finish();
    const std::string diagnostics = captured_diagnostics.finish();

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
    tracker.populate(make_nested_trees());
    report_every_level(tracker);
    tracker.close();

    StdoutCapture captured_output;
    StderrCapture captured_diagnostics;
    auto view =
        create_output_view(OutputMode::TUI, tracker, OutputStyle::QUIET);
    view->start();
    view->stop();
    view.reset();

    const std::string output = captured_output.finish();
    const std::string diagnostics = captured_diagnostics.finish();

    EXPECT_EQ("output line\n", output);
    EXPECT_EQ(
        "/test/root/test-repo: warning line\n"
        "/test/root/test-repo: error line\n",
        diagnostics);
}

TEST(OutputViewTests, TuiViewStopsWhenWorkFinishesBeforeLoopStarts) {
    Tracker tracker;
    tracker.populate(make_test_trees());

    SlowTerminalBuffer terminal;
    {
        const CoutRedirect redirect(terminal);
        auto view = create_output_view(OutputMode::TUI, tracker);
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
        auto view = create_output_view(OutputMode::TUI, tracker);
        view->start();
        stop_or_abort_on_hang(*view);
    }

    EXPECT_NE(std::string::npos, terminal.str().find("\x1b[?1003l"));
    EXPECT_FALSE(input.has_unread_input());
}

TEST(OutputViewTests, TuiViewCostFollowsNewOutput) {
    constexpr std::size_t LINES = 5000;
    constexpr int FRAMES = 200;
    constexpr std::size_t ALLOCATIONS_PER_LINE = 60;

    Tracker tracker;
    tracker.populate(make_test_trees());

    const PipedStdin input;
    KeyPressingTerminalBuffer terminal(input);
    const std::size_t allocations_before = allocation_count;
    {
        const CoutRedirect redirect(terminal);
        auto view = create_output_view(OutputMode::TUI, tracker);
        view->start();
        for (std::size_t i = 0; i < LINES; ++i) {
            tracker.set_phase(
                "/test/root",
                "test-repo",
                RepoPhase::RUNNING,
                "a log line longer than the small string buffer",
                MessageLevel::OUTPUT);
        }
        auto drawn = terminal.press_down(FRAMES);
        EXPECT_EQ(std::future_status::ready, drawn.wait_for(HANG_TIMEOUT));
        stop_or_abort_on_hang(*view);
    }

    EXPECT_LT(
        allocation_count - allocations_before,
        LINES * ALLOCATIONS_PER_LINE);
}
#endif
