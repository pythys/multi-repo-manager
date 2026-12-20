#include "command/repo_run.hpp"
#include "test_utils.hpp"
#include <chrono>
#include <functional>
#include <gtest/gtest.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr int PARENT_SLEEP_MS = 20;

using test_utils::CliResult;

Repo repo(const std::string &name, const std::vector<Repo> &children = {}) {
    return Repo{
        .name = name,
        .remotes = {},
        .branches = {},
        .children = children,
        .messages = {},
    };
}

Tree tree(const std::string &root, const std::vector<Repo> &repos) {
    return Tree{.root = root, .repos = repos, .path = "/disk/" + root};
}

CliResult
run(const std::vector<Tree> &trees,
    const std::function<void(RepoJob &)> &work,
    int jobs = 1) {
    testing::internal::CaptureStdout();
    const int exit_code =
        run_repos(trees, {.jobs = jobs, .success_message = "Done"}, work);
    return CliResult{
        .exit_code = exit_code,
        .output = testing::internal::GetCapturedStdout(),
    };
}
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
    constexpr int kJobs = 4;
    const Repo parent_repo = repo(
        "app",
        {
            repo("app/cloned", {repo("app/cloned/leaf")}),
            repo("app/missing", {repo("app/missing/leaf")}),
        });
    const auto [exit_code, output] = run(
        {tree("work", {parent_repo})},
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
        kJobs);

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
