#include "test_utils.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <atomic>
#include <boost/asio.hpp>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <git2.h>
#include <gtest/gtest.h>
#include <iomanip>
#include <iterator>
#include <poll.h>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <util.h>
#else
#include <pty.h>
#endif

namespace {
namespace fs = std::filesystem;
namespace asio = boost::asio;
using asio::ip::tcp;
using std::chrono::steady_clock;
using test_utils::contains;

constexpr std::chrono::seconds LONGEST_WAIT{20};
constexpr std::chrono::seconds AT_ONCE{3};
constexpr std::chrono::milliseconds PAUSE{20};
constexpr char CTRL_C = '\x03';
constexpr int CANCELLED = 130;
constexpr std::string_view NOTICE = "press Ctrl-C again to exit at once";

template <typename Condition> bool eventually(Condition condition) {
    const auto deadline = steady_clock::now() + LONGEST_WAIT;
    while (!condition()) {
        if (steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(PAUSE);
    }
    return true;
}

std::vector<char *> pointers(std::vector<std::string> &values) {
    std::vector<char *> result;
    result.reserve(values.size() + 1);
    for (auto &value : values) {
        result.push_back(value.data());
    }
    result.push_back(nullptr);
    return result;
}

class Terminal {
  public:
    Terminal(const std::string &type, std::vector<std::string> args) {
        args.insert(args.begin(), MRM_BINARY);
        const char *path = std::getenv("PATH"); // NOLINT(concurrency-mt-unsafe)
        std::vector<std::string> environment = {
            "TERM=" + type,
            "HOME=" + fs::current_path().string(),
            "TMPDIR=" + fs::current_path().string(),
            "PATH=" + std::string(path == nullptr ? "/usr/bin:/bin" : path),
        };
        const auto argv = pointers(args);
        const auto envp = pointers(environment);
        pid_ = forkpty(&terminal_, nullptr, nullptr, nullptr);
        if (pid_ == 0) {
            for (const int signal : {SIGINT, SIGTERM, SIGHUP}) {
                (void)std::signal(signal, SIG_DFL);
            }
            execve(MRM_BINARY, argv.data(), envp.data());
            _exit(EXIT_FAILURE);
        }
        if (pid_ < 0) {
            throw std::runtime_error("Failed to open a terminal");
        }
    }

    ~Terminal() {
        if (pid_ > 0) {
            kill(pid_, SIGKILL);
            waitpid(pid_, nullptr, 0);
        }
        close(terminal_);
    }

    Terminal(const Terminal &) = delete;
    Terminal &operator=(const Terminal &) = delete;

    void type(char key) const {
        EXPECT_EQ(1, write(terminal_, &key, 1));
    }

    void send(int signal) const {
        EXPECT_EQ(0, kill(pid_, signal));
    }

    bool shows(std::string_view text) {
        return eventually([&] {
            read_output();
            return output_.find(text) != std::string::npos;
        });
    }

    int exit_code() {
        int status = 0;
        const bool exited = eventually([&] {
            read_output();
            return waitpid(pid_, &status, WNOHANG) == pid_;
        });
        read_output();
        if (!exited) {
            return -1;
        }
        pid_ = 0;
        return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
    }

    const std::string &output() const {
        return output_;
    }

    bool reports(const std::string &text) const {
        const std::string plain =
            std::regex_replace(output_, std::regex("\x1b\\[[0-9;]*m"), "");
        return std::regex_search(
            plain.substr(std::min(plain.find(NOTICE), plain.size())),
            std::regex(text));
    }

  private:
    void read_output() {
        constexpr std::size_t SIZE = 65536;
        std::string buffer(SIZE, '\0');
        pollfd ready{.fd = terminal_, .events = POLLIN, .revents = 0};
        while (poll(&ready, 1, 0) > 0) {
            const ssize_t size = read(terminal_, buffer.data(), buffer.size());
            if (size <= 0) {
                return;
            }
            const std::string_view fresh(
                buffer.data(),
                static_cast<std::size_t>(size));
            if (fresh.find("\x1b[5n") != std::string_view::npos) {
                constexpr std::string_view REPLY = "\x1b[0n";
                EXPECT_LT(0, write(terminal_, REPLY.data(), REPLY.size()));
            }
            std::ranges::copy_if(
                fresh,
                std::back_inserter(output_),
                [](char ch) { return ch != '\r'; });
        }
    }

    pid_t pid_ = 0;
    int terminal_ = -1;
    std::string output_;
};

std::string packet(const std::string &payload) {
    constexpr std::size_t HEADER_SIZE = 4;
    std::ostringstream line;
    line << std::hex << std::setw(HEADER_SIZE) << std::setfill('0')
         << payload.size() + HEADER_SIZE << payload;
    return line.str();
}

class Server {
  public:
    explicit Server(
        std::vector<std::string> greeting = {},
        std::string endless = "")
        : greeting_(std::move(greeting)), endless_(std::move(endless)) {
        asio::co_spawn(context_, accept(), asio::detached);
        thread_ = std::thread([this] { context_.run(); });
    }

    ~Server() {
        context_.stop();
        thread_.join();
    }

    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;

    static Server endless_transfer() {
        const std::string commit(GIT_OID_HEXSZ, 'a');
        return Server(
            {
                packet(
                    commit + " HEAD" + '\0' +
                    "side-band-64k symref=HEAD:refs/heads/master\n") +
                    packet(commit + " refs/heads/master\n") + "0000",
                packet("NAK\n"),
            },
            packet(
                "\x02"
                "Compressing\n"));
    }

    std::string url(const std::string &scheme) const {
        return scheme + "127.0.0.1:" +
               std::to_string(acceptor_.local_endpoint().port()) + "/repo.git";
    }

    bool transferring() const {
        return eventually([&] { return transferring_.load(); });
    }

  private:
    asio::awaitable<void> accept() {
        while (true) {
            asio::co_spawn(
                context_,
                serve(co_await acceptor_.async_accept(asio::use_awaitable)),
                asio::detached);
        }
    }

    asio::awaitable<void> serve(tcp::socket client) {
        asio::steady_timer timer(context_);
        for (const auto &text : greeting_) {
            co_await asio::async_write(
                client,
                asio::buffer(text),
                asio::use_awaitable);
            timer.expires_after(PAUSE);
            co_await timer.async_wait(asio::use_awaitable);
        }
        while (true) {
            timer.expires_after(PAUSE);
            co_await timer.async_wait(asio::use_awaitable);
            transferring_ = true;
            co_await asio::async_write(
                client,
                asio::buffer(endless_),
                asio::use_awaitable);
        }
    }

    std::vector<std::string> greeting_;
    std::string endless_;
    std::atomic<bool> transferring_ = false;
    asio::io_context context_;
    tcp::acceptor acceptor_{
        context_,
        tcp::endpoint(asio::ip::address_v4::loopback(), 0)};
    std::thread thread_;
};

bool is_running(const std::string &pid_file) {
    return kill(std::stoi(test_utils::read_file(pid_file)), 0) == 0;
}

bool is_stopped(const std::string &pid_file) {
    return eventually([&] { return !is_running(pid_file); });
}

std::vector<std::string> files_named(const std::string &part) {
    std::vector<std::string> names;
    for (const auto &entry : fs::recursive_directory_iterator(".")) {
        if (contains(entry.path().filename().string(), part)) {
            names.push_back(entry.path().string());
        }
    }
    return names;
}

void write_config(
    const std::string &remote,
    const std::string &scenario = "two_repos.yml") {
    test_utils::write_file(
        "mrm.yml",
        std::regex_replace(
            test_utils::read_scenario("cancellation", scenario),
            std::regex("REMOTE"),
            remote));
}

class CancellationTests : public testing::TestWithParam<std::string> {
  protected:
    void SetUp() override {
        test_utils::create_repo("origin", {{"file.txt", "content\n"}});
        write_config(fs::absolute("origin").string());
    }

    static void create_directories() {
        fs::create_directories("work/app");
        fs::create_directories("work/lib");
    }

    static std::vector<std::string> exec(const std::string &command) {
        return {"exec", "--jobs", "1", "--command", command};
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-cancellation"};
};

using PlainCancellationTests = CancellationTests;
} // namespace

TEST_P(CancellationTests, StopsACommandWithItsChildrenAndReports) {
    create_directories();
    Terminal terminal(
        GetParam(),
        exec(
            "echo $$ >pid; (trap '' INT; sleep 60) & echo $! >child; "
            "echo begun; touch started; wait"));
    ASSERT_TRUE(eventually([] { return fs::exists("work/app/started"); }));

    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_FALSE(is_running("work/app/pid"));
    EXPECT_TRUE(is_stopped("work/app/child"));
    EXPECT_FALSE(fs::exists("work/lib/started"));
    EXPECT_TRUE(terminal.shows(NOTICE));
    for (const std::string text : {
             R"(FAILED\W+work/app)",
             "begun",
             "Cancelled",
             R"(QUEUED\W+work/lib)",
         }) {
        EXPECT_TRUE(terminal.reports(text)) << terminal.output();
    }
}

TEST_P(CancellationTests, ASecondCtrlCKillsACommandThatIgnoresTheFirst) {
    create_directories();
    Terminal terminal(
        GetParam(),
        exec(
            "trap '' TERM; echo $$ >pid; touch started; "
            "while :; do sleep 0.1; done"));
    ASSERT_TRUE(eventually([] { return fs::exists("work/app/started"); }));

    terminal.type(CTRL_C);
    ASSERT_TRUE(terminal.shows(NOTICE)) << terminal.output();
    EXPECT_TRUE(is_running("work/app/pid"));

    terminal.type(CTRL_C);
    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_TRUE(is_stopped("work/app/pid"));
}

TEST_P(CancellationTests, ASecondCtrlCLeavesAStuckLoginAndNoRepository) {
    const Server silent;
    write_config(silent.url("ssh://git@"));
    Terminal terminal(GetParam(), {"sync", "--jobs", "1"});
    ASSERT_TRUE(silent.transferring());

    terminal.type(CTRL_C);
    ASSERT_TRUE(terminal.shows(NOTICE)) << terminal.output();
    const auto pressed = steady_clock::now();
    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_LT(steady_clock::now() - pressed, AT_ONCE);
    EXPECT_FALSE(fs::exists("work/app"));

    write_config(fs::absolute("origin").string());
    const auto leftover = files_named("mrm-clone");
    ASSERT_EQ(1U, leftover.size());
    const auto retried = test_utils::run_cli({"mrm", "sync"});
    EXPECT_EQ(0, retried.exit_code) << retried.output;
    EXPECT_EQ("content\n", test_utils::read_file("work/app/file.txt"));
    EXPECT_EQ(leftover, files_named("mrm-clone"));
}

TEST_P(CancellationTests, ACancelledCloneLeavesNothing) {
    const Server server = Server::endless_transfer();
    write_config(server.url("git://"));
    Terminal terminal(GetParam(), {"sync", "--jobs", "1"});
    ASSERT_TRUE(server.transferring());

    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_TRUE(terminal.reports(R"(QUEUED\W+work/lib)")) << terminal.output();
    EXPECT_TRUE(!fs::exists("work") || fs::is_empty("work"));
}

TEST_P(CancellationTests, ACloneCancelledBeforeItsBranchesAreSetLeavesNothing) {
    const Server server = Server::endless_transfer();
    write_config(server.url("git://"), "fork.yml");
    Terminal terminal(GetParam(), {"sync"});
    ASSERT_TRUE(server.transferring());

    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_TRUE(fs::is_empty("work"));
}

TEST_P(CancellationTests, ACancelledUpdateLeavesTheRepositoryAsItWas) {
    const Server server = Server::endless_transfer();
    GitManager::clone(fs::absolute("origin").string(), "work/app");
    GitManager::set_remote_url(
        "work/app",
        {.name = "origin", .url = server.url("git://")});
    const auto before = test_utils::snapshot_repo("work/app");
    Terminal terminal(GetParam(), {"update", "--find", "work"});
    ASSERT_TRUE(server.transferring());

    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_EQ(before, test_utils::snapshot_repo("work/app"));
    EXPECT_TRUE(files_named(".lock").empty());
    EXPECT_TRUE(files_named("tmp_").empty());
}

TEST_P(CancellationTests, ACancelledConfigFetchLeavesNothing) {
    const std::vector<std::vector<std::string>> commands{
        {"list"},
        {"diff"},
        {"sync", "--prune"},
    };
    for (auto command : commands) {
        SCOPED_TRACE(command.front());
        const Server server = Server::endless_transfer();
        command.insert(
            command.end(),
            {"--config", server.url("git://") + "//mrm.yml"});
        Terminal terminal(GetParam(), command);
        ASSERT_TRUE(server.transferring());
        EXPECT_FALSE(files_named("mrm-config").empty());

        terminal.type(CTRL_C);

        EXPECT_EQ(CANCELLED, terminal.exit_code());
        EXPECT_TRUE(files_named("mrm-config").empty());
        EXPECT_TRUE(terminal.shows("Cancelled")) << terminal.output();
        EXPECT_FALSE(terminal.reports("Failed")) << terminal.output();
    }
}

TEST_P(CancellationTests, ASecondCtrlCLeavesAStuckConfigFetch) {
    const Server silent;
    Terminal terminal(
        GetParam(),
        {"list", "--config", silent.url("ssh://git@") + "//mrm.yml"});
    ASSERT_TRUE(silent.transferring());

    terminal.type(CTRL_C);
    ASSERT_TRUE(terminal.shows(NOTICE)) << terminal.output();
    const auto pressed = steady_clock::now();
    terminal.type(CTRL_C);

    EXPECT_EQ(CANCELLED, terminal.exit_code());
    EXPECT_LT(steady_clock::now() - pressed, AT_ONCE);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    CancellationTests,
    testing::Values("dumb", "xterm-256color"),
    [](const auto &tested) {
        return tested.param == "dumb" ? "Plain" : "TerminalView";
    });

TEST_F(PlainCancellationTests, SigtermAndSighupStopACommandToo) {
    create_directories();
    for (const std::string type : {"dumb", "xterm-256color"}) {
        for (const int signal : {SIGTERM, SIGHUP}) {
            SCOPED_TRACE(type + " " + std::to_string(signal));
            fs::remove("work/app/started");
            Terminal terminal(
                type,
                exec("echo $$ >pid; touch started; sleep 60"));
            ASSERT_TRUE(
                eventually([] { return fs::exists("work/app/started"); }));

            terminal.send(signal);

            EXPECT_EQ(CANCELLED, terminal.exit_code());
            EXPECT_TRUE(is_stopped("work/app/pid"));
        }
    }
}

TEST_F(PlainCancellationTests, AReaderThatGoesAwayDoesNotStopTheRun) {
    const std::string piped =
        "{ " MRM_BINARY " sync --jobs 1 2>&1; echo $? >code; } | head -1";
    // NOLINTNEXTLINE(cert-env33-c,bugprone-command-processor,concurrency-mt-unsafe)
    EXPECT_EQ(0, std::system((piped + " >first").c_str()));

    EXPECT_EQ("[SUCCEEDED] work/app\n", test_utils::read_file("first"));
    EXPECT_EQ("0\n", test_utils::read_file("code"));
    EXPECT_TRUE(fs::exists("work/lib/file.txt"));
    EXPECT_TRUE(files_named(".lock").empty());
}

TEST_F(PlainCancellationTests, OneOfTwoSyncsAtOnceEndsWithTheWholeRepository) {
    constexpr int ROUNDS = 6;
    for (int round = 0; round < ROUNDS; ++round) {
        SCOPED_TRACE(round);
        fs::remove_all("work");
        if (round % 2 == 0) {
            create_directories();
        }
        Terminal first("dumb", {"sync"});
        Terminal second("dumb", {"sync"});
        const int first_code = first.exit_code();
        const int second_code = second.exit_code();

        EXPECT_LE(0, std::min(first_code, second_code));
        for (const std::string repo : {"work/app", "work/lib"}) {
            EXPECT_EQ("content\n", test_utils::read_file(repo + "/file.txt"))
                << first.output() << second.output();
            EXPECT_FALSE(GitManager::get_status(repo).has_changes);
        }
        EXPECT_TRUE(files_named("mrm-clone").empty());
    }
}

TEST_F(PlainCancellationTests, CommandsKeepTheDefaultSigpipe) {
    create_directories();
    const auto [exit_code, output] = test_utils::run_cli({
        "mrm",
        "exec",
        "--quiet",
        "--command",
        "sh -c 'kill -PIPE $$'; echo $?; yes | head -1",
    });

    EXPECT_EQ(0, exit_code);
    EXPECT_EQ("141\ny\n141\ny\n", output);
}
