#include "test_utils.hpp"
#include "vcs/git_manager.hpp"
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address_v4.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <chrono>
#include <exception>
#include <filesystem>
#include <functional>
#include <git2.h>
#include <gtest/gtest.h>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using boost::asio::ip::tcp;
using test_utils::contains;
using test_utils::TempDir;

constexpr std::chrono::seconds LONGEST_WAIT{10};

class SilentServer {
    boost::asio::io_context context_;
    tcp::acceptor acceptor_{
        context_,
        tcp::endpoint(boost::asio::ip::address_v4::loopback(), 0)};

  public:
    std::string url(const std::string &scheme) const {
        return scheme + "://127.0.0.1:" +
               std::to_string(acceptor_.local_endpoint().port()) + "/repo.git";
    }
};

int server_timeout(git_libgit2_opt_t option) {
    int milliseconds = -1;
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    EXPECT_EQ(0, git_libgit2_opts(option, &milliseconds));
    return milliseconds;
}

void expect_timeouts(int milliseconds) {
    EXPECT_EQ(milliseconds, server_timeout(GIT_OPT_GET_SERVER_TIMEOUT));
    EXPECT_EQ(milliseconds, server_timeout(GIT_OPT_GET_SERVER_CONNECT_TIMEOUT));
}

void expect_timeout(
    const std::function<void()> &operation,
    const std::string &message = "could not read from socket: timed out") {
    const auto start = std::chrono::steady_clock::now();
    std::string error;
    try {
        operation();
    } catch (const std::exception &e) {
        error = e.what();
    }
    EXPECT_TRUE(contains(error, message)) << error;
    EXPECT_LT(std::chrono::steady_clock::now() - start, LONGEST_WAIT);
}

class ServerTimeoutTests : public testing::Test {
  protected:
    void SetUp() override {
        GitManager::set_server_timeout(1);
    }

    void TearDown() override {
        GitManager::set_server_timeout(0);
    }

    std::string repo_with_remote(const std::string &url) const {
        const fs::path repo = scratch_.path() / "repo";
        test_utils::create_repo(repo, {{"file.txt", "content"}});
        GitManager::add_remote(repo.string(), {.name = "origin", .url = url});
        test_utils::append_to_config(
            repo,
            "[branch \"master\"]\n\tremote = origin\n"
            "\tmerge = refs/heads/master\n");
        return repo.string();
    }

    std::string destination(const std::string &name) const {
        return (scratch_.path() / name).string();
    }

  private:
    TempDir scratch_;
};
} // namespace

TEST_F(ServerTimeoutTests, CloneFromASilentServerFails) {
    const SilentServer server;
    const std::string timed_out = "could not read from socket: timed out";
    const std::map<std::string, std::string> messages = {
        {"git", timed_out},
        {"http", timed_out},
        {"https", "SSL error"},
    };
    for (const auto &[scheme, message] : messages) {
        SCOPED_TRACE(scheme);
        expect_timeout(
            [&] { GitManager::clone(server.url(scheme), destination(scheme)); },
            message);
        EXPECT_FALSE(fs::exists(destination(scheme)));
    }
}

TEST_F(ServerTimeoutTests, FetchAndPushToASilentServerFail) {
    const SilentServer server;
    const std::string repo = repo_with_remote(server.url("git"));
    expect_timeout([&] { GitManager::fetch_branch(repo, "origin", "master"); });
    expect_timeout([&] { GitManager::fast_forward(repo); });
    expect_timeout([&] {
        GitManager::push(repo, "origin", "refs/heads/master", "master");
    });
}

TEST_F(ServerTimeoutTests, TheCommandLineSetsTheTimeoutOfEveryCommand) {
    const SilentServer server;
    const std::string repo = repo_with_remote(server.url("git"));
    expect_timeout([&] {
        test_utils::StderrCapture capture;
        const auto [exit_code, output] = test_utils::run_cli(
            {"mrm", "update", "--find", repo, "--timeout", "1"});
        EXPECT_EQ(1, exit_code);
        throw std::runtime_error(output + capture.finish());
    });

    struct Case {
        std::vector<std::string> args;
        int milliseconds;
    };
    const std::vector<Case> cases = {
        {.args = {"sync", "--timeout", "7"}, .milliseconds = 7000},
        {.args = {"update", "--timeout", "0"}, .milliseconds = 0},
        {
            .args = {"remotesync", "-T", "2147483647"},
            .milliseconds = 2147483000,
        },
        {.args = {"list"}, .milliseconds = 300000},
        {.args = {"sync"}, .milliseconds = 300000},
    };
    for (auto [args, milliseconds] : cases) {
        SCOPED_TRACE(testing::PrintToString(args));
        args.insert(args.begin(), "mrm");
        args.insert(args.end(), {"--config", destination("missing.yml")});
        if (args.at(1) == "remotesync") {
            args.insert(args.end(), {"-s", "a", "-t", "b", "-b", "master"});
        }
        EXPECT_NE("", test_utils::cli_error(args));
        expect_timeouts(milliseconds);
    }
}
