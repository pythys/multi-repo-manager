#include "persistence/discovery.hpp"
#include "core/nesting.hpp"
#include "core/tree.hpp"
#include "util/common.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

bool is_accessible_directory(const fs::path &path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
}

bool has_entries(const fs::path &path) {
    std::error_code ec;
    fs::directory_iterator it(
        path,
        fs::directory_options::skip_permission_denied,
        ec);
    return !ec && it != fs::directory_iterator{};
}

bool is_git_repo(const fs::path &dir) {
    const fs::path git_dir = dir / ".git";
    return is_accessible_directory(git_dir) && has_entries(git_dir);
}

std::error_code listing_error(const fs::path &dir) {
    std::error_code ec;
    const fs::directory_iterator entries(dir, ec);
    return ec;
}

bool lists_git_directory(const fs::path &dir) {
    std::error_code ec;
    return std::ranges::any_of(
        fs::directory_iterator(dir, ec),
        [](const fs::directory_entry &entry) {
            std::error_code type_ec;
            return entry.path().filename() == ".git" &&
                   (entry.is_directory(type_ec) || type_ec);
        });
}

bool is_unreadable_repo(const fs::path &dir) {
    const fs::path git_dir = dir / ".git";
    std::error_code ec;
    const fs::file_type type = fs::status(git_dir, ec).type();
    if (type == fs::file_type::directory) {
        return static_cast<bool>(listing_error(git_dir));
    }
    return (type == fs::file_type::none || type == fs::file_type::unknown) &&
           lists_git_directory(dir);
}

struct ScanPolicy {
    std::function<bool(const fs::path &)> is_repo;
    std::function<void(const fs::path &)> before_read;
    std::function<void(const fs::path &, const std::exception &)> on_repo_error;
    std::function<void(const fs::path &)> before_descend;
    std::function<void(const fs::path &, const std::error_code &)>
        on_walk_error;
};

struct ScanResult {
    std::vector<Repo> repos;
    std::set<std::string> names;
};

ScanResult scan_repos(
    const std::string &path,
    int min_depth,
    int max_depth,
    const ScanPolicy &policy) {
    ScanResult result;
    const fs::path root(path);
    if (!is_accessible_directory(root)) {
        return result;
    }

    const auto collect = [&](const fs::path &dirpath) {
        const std::string name = fs::relative(dirpath, root).string();
        const int depth = repo_depth(result.names, name);
        result.names.insert(name);
        if (depth < min_depth || depth > max_depth) {
            return depth >= max_depth;
        }

        try {
            policy.before_read(dirpath);
            Repo repo;
            repo.name = name;
            repo.remotes = GitManager::get_remotes(dirpath);
            repo.branches = GitManager::get_branches(dirpath);
            result.repos.push_back(repo);
        } catch (const std::exception &e) {
            policy.on_repo_error(dirpath, e);
        }
        return depth >= max_depth;
    };

    if (policy.is_repo(root)) {
        collect(root);
    }

    if (max_depth == 0) {
        return result;
    }

    using Walker = fs::recursive_directory_iterator;
    std::error_code ec;
    Walker it(root, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        policy.on_walk_error(root, ec);
        return result;
    }
    const Walker end;
    while (it != end) {
        const bool is_symlink = it->is_symlink(ec);
        if (ec || is_symlink || !it->is_directory(ec)) {
            if (ec && ec != std::errc::no_such_file_or_directory) {
                policy.on_walk_error(it->path(), ec);
            }
            ec.clear();
            it.increment(ec);
            continue;
        }

        const fs::path dirpath = it->path();
        const std::string filename = dirpath.filename().string();
        if (filename == ".git") {
            it.disable_recursion_pending();
            it.increment(ec);
            continue;
        }

        if (policy.is_repo(dirpath) && collect(dirpath)) {
            it.disable_recursion_pending();
        } else {
            policy.before_descend(dirpath);
        }

        it.increment(ec);
    }
    if (ec) {
        policy.on_walk_error(root, ec);
    }

    std::ranges::sort(result.repos, [](const Repo &prev, const Repo &next) {
        return prev.name < next.name;
    });

    return result;
}

bool is_denied(const std::error_code &ec) {
    return ec == std::errc::permission_denied;
}

bool is_listing_denied(const fs::path &dir) {
    return is_denied(listing_error(dir));
}

bool is_hidden_by_permissions(const fs::path &root, const fs::path &name) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        return is_denied(ec);
    }

    fs::path dir = root;
    bool unlisted = false;
    for (const auto &part : name) {
        if (part == ".") {
            continue;
        }
        unlisted = unlisted || is_listing_denied(dir);
        dir /= part;
        const fs::file_status status = fs::symlink_status(dir, ec);
        if (is_denied(ec)) {
            return true;
        }
        if (!fs::is_directory(status)) {
            return false;
        }
    }

    const fs::path git_dir = dir / ".git";
    if (!fs::is_directory(git_dir, ec)) {
        return is_denied(ec);
    }
    return is_listing_denied(git_dir) || (unlisted && is_git_repo(dir));
}

void fail_scan(const fs::path &path, const std::error_code &ec) {
    throw std::runtime_error(
        "Cannot scan " + path.string() + ": " + ec.message());
}

void require_listable_unless_denied(
    const fs::path &dir,
    const std::function<void(const fs::path &)> &on_unlisted) {
    const std::error_code ec = listing_error(dir);
    if (is_denied(ec)) {
        std::cerr << "Warning: cannot list " << dir.string() << ": "
                  << ec.message() << '\n';
        if (on_unlisted) {
            on_unlisted(dir);
        }
    } else if (ec) {
        fail_scan(dir, ec);
    }
}

void require_readable_metadata(const fs::path &dir) {
    const fs::path git_dir = dir / ".git";
    if (const std::error_code ec = listing_error(git_dir)) {
        throw std::runtime_error(
            "cannot list " + git_dir.string() + ": " + ec.message());
    }
    for (const char *name : {"config", "packed-refs"}) {
        const fs::path path = git_dir / name;
        std::error_code ec;
        if (fs::exists(path, ec) && !std::ifstream(path).is_open()) {
            throw std::runtime_error("cannot open " + path.string());
        }
    }

    std::error_code ec;
    const fs::path heads = git_dir / "refs" / "heads";
    fs::recursive_directory_iterator it(heads, ec);
    while (!ec && it != fs::recursive_directory_iterator{}) {
        it.increment(ec);
    }
    if (is_denied(ec)) {
        throw std::runtime_error(
            "cannot list " + heads.string() + ": " + ec.message());
    }
    GitManager::check_tracked_branches(dir.string());
}

std::vector<std::string> missing_names(
    const std::vector<Repo> &declared,
    const std::set<std::string> &found) {
    std::set<std::string> names;
    for (const auto &repo : declared) {
        const fs::path name = fs::path(repo.name).lexically_normal();
        const bool outside_root =
            name.empty() || name.is_absolute() || *name.begin() == "..";
        if (!outside_root) {
            names.insert(normalize_path(name.string()));
        }
    }
    std::erase_if(names, [&](const std::string &name) {
        return found.contains(name);
    });
    return {names.begin(), names.end()};
}
} // namespace

std::string normalize_path(const std::string &path) {
    const fs::path fsp(path);
    std::string normalized = fsp.lexically_normal().string();
    if (normalized.starts_with("./")) {
        normalized = normalized.substr(2);
    }
    if (normalized.size() > 1 && normalized.back() == '/') {
        normalized.pop_back();
    }
    return normalized;
}

void require_listable(const std::string &path) {
    if (const std::error_code ec = listing_error(path)) {
        fail_scan(path, ec);
    }
}

std::vector<Repo>
find_repos(const std::string &path, int min_depth, int max_depth) {
    const ScanPolicy lenient{
        .is_repo = is_git_repo,
        .before_read = [](const fs::path &) {},
        .on_repo_error =
            [](const fs::path &dir, const std::exception &e) {
                std::cerr << "Skipping " << dir << ": " << e.what() << '\n';
            },
        .before_descend = [](const fs::path &) {},
        .on_walk_error = [](const fs::path &, const std::error_code &) {},
    };
    return scan_repos(path, min_depth, max_depth, lenient).repos;
}

std::vector<Repo> find_repos_strict(
    const std::string &path,
    const std::vector<Repo> &declared,
    int min_depth,
    int max_depth,
    const std::function<void(const fs::path &)> &on_unlisted) {
    const ScanPolicy strict{
        .is_repo =
            [](const fs::path &dir) {
                return is_git_repo(dir) || is_unreadable_repo(dir);
            },
        .before_read = require_readable_metadata,
        .on_repo_error =
            [](const fs::path &dir, const std::exception &e) {
                throw std::runtime_error(
                    "Cannot read repository " + dir.string() + ": " + e.what());
            },
        .before_descend =
            [&](const fs::path &dir) {
                require_listable_unless_denied(dir, on_unlisted);
            },
        .on_walk_error = fail_scan,
    };
    ScanResult scan = scan_repos(path, min_depth, max_depth, strict);

    for (const auto &name : missing_names(declared, scan.names)) {
        if (!is_hidden_by_permissions(path, name)) {
            continue;
        }
        const int depth = repo_depth(scan.names, name);
        scan.names.insert(name);
        if (depth >= min_depth && depth <= max_depth) {
            throw std::runtime_error(
                "Cannot read repository " + construct_repo_path(path, name) +
                ": permission denied");
        }
    }
    return scan.repos;
}
