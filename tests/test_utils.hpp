#ifndef TESTS_TEST_UTILS_HPP_
#define TESTS_TEST_UTILS_HPP_

#include "cli.hpp"
#include "vcs/git_manager.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <git2.h>
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <vector>

namespace test_utils {

namespace fs = std::filesystem;

class TempDir {
  public:
    explicit TempDir(const std::string &prefix = "mrm-test") {
        const auto unique = std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        path_ = fs::temp_directory_path() / (prefix + "-" + unique);
        fs::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }

    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;

    const fs::path &path() const {
        return path_;
    }

  private:
    fs::path path_;
};

class CurrentPathGuard {
  public:
    CurrentPathGuard() : saved_(fs::current_path()) {}

    ~CurrentPathGuard() {
        std::error_code ec;
        fs::current_path(saved_, ec);
    }

    CurrentPathGuard(const CurrentPathGuard &) = delete;
    CurrentPathGuard &operator=(const CurrentPathGuard &) = delete;

  private:
    fs::path saved_;
};

class ScopedTempCwd {
  public:
    explicit ScopedTempCwd(const std::string &prefix = "mrm-test")
        : temp_(prefix) {
        fs::current_path(temp_.path());
    }

    const fs::path &path() const {
        return temp_.path();
    }

    ScopedTempCwd(const ScopedTempCwd &) = delete;
    ScopedTempCwd &operator=(const ScopedTempCwd &) = delete;

  private:
    TempDir temp_;
    CurrentPathGuard cwd_guard_;
};

inline std::string read_file(const fs::path &path) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return "";
    }
    return std::string(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>());
}

inline void write_file(const fs::path &path, const std::string &content) {
    std::ofstream file(path);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to write file: " + path.string());
    }
    file << content;
}

inline void commit_files(
    const fs::path &repo,
    const std::map<std::string, std::string> &files) {
    for (const auto &[name, content] : files) {
        fs::create_directories((repo / name).parent_path());
        write_file(repo / name, content);
    }
    GitManager::commit(repo.string(), "commit");
}

inline void create_repo(
    const fs::path &path,
    const std::map<std::string, std::string> &files = {}) {
    GitManager::init(path.string(), "master");
    commit_files(path, files);
}

inline void add_worktree(
    const fs::path &repo,
    const std::string &branch,
    const fs::path &path) {
    git_repository *opened = nullptr;
    git_worktree *worktree = nullptr;
    EXPECT_EQ(0, git_repository_open(&opened, repo.string().c_str()));
    EXPECT_EQ(
        0,
        git_worktree_add(
            &worktree,
            opened,
            branch.c_str(),
            path.string().c_str(),
            nullptr));
    git_worktree_free(worktree);
    git_repository_free(opened);
}

inline void detach_head(const fs::path &repo) {
    git_repository *opened = nullptr;
    EXPECT_EQ(0, git_repository_open(&opened, repo.string().c_str()));
    EXPECT_EQ(0, git_repository_detach_head(opened));
    git_repository_free(opened);
}

inline std::map<std::string, std::string> snapshot_repo(const fs::path &repo) {
    std::map<std::string, std::string> files;
    for (const auto &entry : fs::recursive_directory_iterator(repo)) {
        const std::string name =
            entry.path().lexically_relative(repo).generic_string();
        if (entry.is_regular_file() &&
            (!name.starts_with(".git/") ||
             name.starts_with(".git/refs/heads/") || name == ".git/HEAD" ||
             name == ".git/MERGE_HEAD" || name == ".git/index" ||
             name == ".git/refs/stash")) {
            files[name] = read_file(entry.path());
        }
    }
    return files;
}

inline std::string
read_scenario(const std::string &group, const std::string &name) {
    return read_file(fs::path(TEST_RESOURCES_DIR) / "scenarios" / group / name);
}

inline std::string install_scenario(
    const std::string &group,
    const std::string &name,
    const fs::path &directory = ".") {
    fs::create_directories(directory);
    const fs::path config = directory / name;
    write_file(config, read_scenario(group, name));
    return config.string();
}

struct CliResult {
    int exit_code;
    std::string output;
};

inline CliResult run_cli(std::vector<std::string> args) {
    std::vector<char *> argv;
    argv.reserve(args.size());
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    testing::internal::CaptureStdout();
    const int exit_code = parse_cli(static_cast<int>(argv.size()), argv.data());
    return CliResult{
        .exit_code = exit_code,
        .output = testing::internal::GetCapturedStdout(),
    };
}

inline CliResult sync(
    const std::string &scenario,
    const std::vector<std::string> &options = {}) {
    std::vector<std::string> args = {
        "mrm",
        "sync",
        "--config",
        install_scenario("sync", scenario),
    };
    args.insert(args.end(), options.begin(), options.end());
    return run_cli(args);
}

inline std::string cli_error(const std::vector<std::string> &args) {
    try {
        run_cli(args);
    } catch (const std::exception &e) {
        testing::internal::GetCapturedStdout();
        return e.what();
    }
    return "";
}

inline bool contains(const std::string &haystack, const std::string &needle) {
    return haystack.find(needle) != std::string::npos;
}

} // namespace test_utils

#endif // TESTS_TEST_UTILS_HPP_
