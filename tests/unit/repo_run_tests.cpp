#include "command/repo_run.hpp"
#include "test_utils.hpp"
#include "util/cancellation.hpp"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <future>
#include <gtest/gtest.h>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr int PARENT_SLEEP_MS = 20;
constexpr std::chrono::seconds PROGRESS_TIMEOUT{20};

using test_utils::CliResult;

using Parents = std::vector<std::optional<std::size_t>>;

Repo repo(const std::string &name) {
    return Repo{
        .name = name,
        .remotes = {},
        .branches = {},
    };
}

Tree tree(const std::string &root, const std::vector<Repo> &repos) {
    return Tree{.root = root, .repos = repos, .path = "/disk/" + root};
}

CliResult
run(const std::vector<Tree> &trees,
    const std::function<void(RepoJob &)> &work,
    int jobs = 1,
    const Parents &parents = {}) {
    test_utils::StdoutCapture capture;
    const int exit_code = run_repos(
        trees,
        {.jobs = jobs, .success_message = "Done", .parents = parents},
        work);
    return CliResult{
        .exit_code = exit_code,
        .output = capture.finish(),
    };
}

std::string progress_of(
    const std::vector<Tree> &trees,
    const std::function<void(RepoJob &)> &work,
    int jobs = 1) {
    test_utils::StderrCapture capture;
    run(trees, work, jobs);
    return capture.finish();
}

class FirstLineBuffer final : public std::stringbuf {
  public:
    FirstLineBuffer() : previous_(std::cerr.rdbuf(this)) {}

    ~FirstLineBuffer() override {
        std::cerr.rdbuf(previous_);
    }

    FirstLineBuffer(const FirstLineBuffer &) = delete;
    FirstLineBuffer &operator=(const FirstLineBuffer &) = delete;

    std::future<std::string> first_line() {
        return line_.get_future();
    }

  protected:
    int sync() override {
        const std::string text = str();
        if (!seen_ && text.ends_with('\n')) {
            seen_ = true;
            line_.set_value(text);
        }
        return std::stringbuf::sync();
    }

  private:
    std::streambuf *previous_;
    std::promise<std::string> line_;
    bool seen_ = false;
};
} // namespace

TEST(RepoRunTests, EveryRepoRunsItsOwnJobAndSucceeds) {
    const auto [exit_code, output] = run(
        {tree("work", {repo("app")}), tree("fork", {repo("app"), repo("lib")})},
        [](RepoJob &job) { job.output(job.path()); });

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[SUCCEEDED] work/app\n"
        "  - /disk/work/app\n"
        "  - Done\n"
        "\n"
        "fork\n"
        "[SUCCEEDED] fork/app\n"
        "  - /disk/fork/app\n"
        "  - Done\n"
        "[SUCCEEDED] fork/lib\n"
        "  - /disk/fork/lib\n"
        "  - Done\n",
        output);
}

TEST(RepoRunTests, ThrowingJobsFailTheirRepoAndLeaveTheOthersAlone) {
    const auto [exit_code, output] = run(
        {tree("work", {repo("bad"), repo("odd"), repo("mute"), repo("good")})},
        [](const RepoJob &job) {
            if (job.repo().name == "bad") {
                throw std::runtime_error("boom");
            }
            if (job.repo().name == "odd") {
                // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
                throw std::string("odd");
            }
            if (job.repo().name == "mute") {
                throw std::runtime_error("");
            }
        });

    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[FAILED] work/bad\n"
        "  - boom\n"
        "[FAILED] work/odd\n"
        "  - Unknown error\n"
        "[FAILED] work/mute\n"
        "  - Unknown error\n"
        "[SUCCEEDED] work/good\n"
        "  - Done\n",
        output);
}

TEST(RepoRunTests, AFailedRepoStaysFailedWhateverTheJobReportsLater) {
    const auto [exit_code, output] =
        run({tree("work", {repo("app")})}, [](RepoJob &job) {
            job.fail("[master] diverged");
            job.output("[develop] Synced");
        });

    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[FAILED] work/app\n"
        "  - [master] diverged\n"
        "  - [develop] Synced\n",
        output);
}

TEST(RepoRunTests, ChildrenRunAfterTheirParentAndDecideWhatItsFailureMeans) {
    constexpr int JOBS = 4;
    const Tree nested = tree(
        "work",
        {
            repo("app"),
            repo("app/cloned"),
            repo("app/cloned/leaf"),
            repo("app/missing"),
            repo("app/missing/leaf"),
        });
    const auto [exit_code, output] =
        run({nested},
            [](RepoJob &job) {
                const RepoJob *parent = job.parent();
                if (parent == nullptr) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(PARENT_SLEEP_MS));
                    job.fail("offline");
                    return;
                }
                if (parent->failed() && job.repo().name != "app/cloned") {
                    job.fail("Skipped: " + parent->repo().name);
                }
            },
            JOBS,
            {std::nullopt, 0, 1, 0, 3});

    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[FAILED] work/app\n"
        "  - offline\n"
        "[SUCCEEDED] work/app/cloned\n"
        "  - Done\n"
        "[SUCCEEDED] work/app/cloned/leaf\n"
        "  - Done\n"
        "[FAILED] work/app/missing\n"
        "  - Skipped: app\n"
        "[FAILED] work/app/missing/leaf\n"
        "  - Skipped: app/missing\n",
        output);
}

TEST(RepoRunTests, HiddenReposLeaveTheReportUnlessTheyFail) {
    const auto [exit_code, output] =
        run({tree("work", {repo("clean"), repo("broken"), repo("edited")})},
            [](RepoJob &job) {
                if (job.repo().name != "edited") {
                    job.hide_on_success();
                }
                if (job.repo().name == "broken") {
                    throw std::runtime_error("unreadable");
                }
            });

    EXPECT_EQ(1, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[FAILED] work/broken\n"
        "  - unreadable\n"
        "[SUCCEEDED] work/edited\n"
        "  - Done\n",
        output);
}

TEST(RepoRunTests, ACancelledRunFinishesItsStepAndStartsNoOtherRepo) {
    const CancelScope scope;
    test_utils::StderrCapture progress;
    const auto [exit_code, output] =
        run({tree("work", {repo("app"), repo("app/child"), repo("lib")})},
            [](RepoJob &job) {
                request_cancel();
                job.output("step finished");
            },
            1,
            {std::nullopt, 0, std::nullopt});

    EXPECT_EQ(130, exit_code);
    EXPECT_EQ(
        "mrm report\n"
        "\n"
        "work\n"
        "[SUCCEEDED] work/app\n"
        "  - step finished\n"
        "  - Done\n"
        "[QUEUED] work/app/child\n"
        "[QUEUED] work/lib\n",
        output);
    EXPECT_FALSE(test_utils::contains(progress.finish(), "work/lib"));
}

TEST(RepoRunTests, EachRepoIsAnnouncedOnceWhenItFinishes) {
    const std::string progress = progress_of(
        {tree("work", {repo("app"), repo("bad")}), tree("fork", {repo("app")})},
        [](RepoJob &job) {
            job.output("line");
            if (job.repo().name == "bad") {
                job.fail("[master] diverged");
                job.output("[develop] Synced");
                job.fail("[old] diverged");
            }
        });

    EXPECT_EQ(
        "[SUCCEEDED] work/app\n"
        "[FAILED] work/bad\n"
        "[SUCCEEDED] fork/app\n",
        progress);
}

TEST(RepoRunTests, AFinishedRepoIsAnnouncedWhileOthersStillRun) {
    FirstLineBuffer terminal;
    auto first_line = terminal.first_line();
    std::string seen;
    run({tree("work", {repo("first"), repo("second")})},
        [&](const RepoJob &job) {
            if (job.repo().name == "second" &&
                first_line.wait_for(PROGRESS_TIMEOUT) ==
                    std::future_status::ready) {
                seen = first_line.get();
            }
        });

    EXPECT_EQ("[SUCCEEDED] work/first\n", seen);
}

TEST(RepoRunTests, HiddenReposAreNotAnnouncedUnlessTheyFail) {
    const std::string progress = progress_of(
        {tree("work", {repo("clean"), repo("broken"), repo("edited")})},
        [](RepoJob &job) {
            if (job.repo().name != "edited") {
                job.hide_on_success();
            }
            if (job.repo().name == "broken") {
                throw std::runtime_error("unreadable");
            }
        });

    EXPECT_EQ("[FAILED] work/broken\n[SUCCEEDED] work/edited\n", progress);
}

TEST(RepoRunTests, AnnouncementsOfParallelJobsDoNotMix) {
    constexpr int JOBS = 8;
    constexpr int REPOS = 200;
    std::vector<Repo> repos;
    std::vector<std::string> expected;
    for (int i = 0; i < REPOS; ++i) {
        repos.push_back(repo("app-" + std::to_string(i)));
        expected.push_back("[SUCCEEDED] work/app-" + std::to_string(i));
    }
    std::istringstream progress(progress_of(
        {tree("work", repos)},
        [](RepoJob &job) { job.output("line"); },
        JOBS));
    std::vector<std::string> lines;
    for (std::string line; std::getline(progress, line);) {
        lines.push_back(line);
    }
    std::ranges::sort(lines);
    std::ranges::sort(expected);

    EXPECT_EQ(expected, lines);
}

TEST(RepoRunTests, QuietRunsAnnounceNothing) {
    test_utils::StdoutCapture output;
    test_utils::StderrCapture progress;
    run_repos(
        {tree("work", {repo("app"), repo("bad")})},
        {.quiet = true, .success_message = "Done"},
        [](RepoJob &job) {
            job.output("line of " + job.repo().name);
            if (job.repo().name == "bad") {
                job.fail("boom");
            }
        });

    EXPECT_EQ("work/bad: boom\n", progress.finish());
    EXPECT_EQ("line of app\nline of bad\n", output.finish());
}
