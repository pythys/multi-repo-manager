#include "command/staged_clone.hpp"
#include "command/sync_action.hpp"
#include "util/cancellation.hpp"
#include "util/unique_directory.hpp"
#include <algorithm>
#include <boost/algorithm/string/replace.hpp>
#include <exception>
#include <ranges>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace {
std::vector<fs::directory_entry> list_directory(const fs::path &directory) {
    return {fs::directory_iterator(directory), {}};
}

void require_empty_directory(const fs::path &path) {
    const auto entries = fs::is_directory(path)
                             ? list_directory(path)
                             : std::vector{fs::directory_entry(path)};
    if (entries.empty()) {
        return;
    }
    std::string message = "Failed to clone repository in " + path.string() +
                          ": '" + path.string() +
                          "' exists and is not an empty directory";
    const auto unfinished = std::ranges::find_if(entries, is_staging);
    if (unfinished != entries.end()) {
        message += "; it holds the unfinished clone '" +
                   unfinished->path().string() +
                   "', delete that unless another mrm is running";
    }
    throw std::runtime_error(message);
}

void fail_occupied() {
    throw std::runtime_error("Changed during sync: files are now on disk");
}

void fill_directory(const fs::path &staging, const fs::path &path) {
    const fs::path git_dir = path / ".git";
    if (!fs::create_directory(git_dir)) {
        fail_occupied();
    }
    const auto is_expected = [&](const fs::directory_entry &entry) {
        return entry.path() == git_dir || is_staging(entry);
    };
    if (!std::ranges::all_of(list_directory(path), is_expected)) {
        fs::remove(git_dir);
        fail_occupied();
    }
    for (const auto &entry : list_directory(staging)) {
        if (entry.path().filename() != ".git") {
            fs::rename(entry, path / entry.path().filename());
        }
    }
    std::error_code ec;
    fs::rename(staging / ".git", git_dir, ec);
    if (ec) {
        fs::remove(git_dir);
        fs::rename(staging / ".git", git_dir);
    }
}

void move_into_place(const fs::path &staging, const fs::path &path) {
    std::error_code ec;
    fs::rename(staging, path, ec);
    if (ec && fs::exists(path)) {
        fail_occupied();
    }
    if (ec) {
        throw std::runtime_error(
            "Failed to create " + path.string() + ": " + ec.message());
    }
}
} // namespace

bool is_staging(const fs::path &path) {
    return path.filename().string().starts_with(STAGING_PREFIX);
}

void clone_repository(
    const std::string &repo_path,
    const std::vector<SyncAction> &actions) {
    const fs::path normal = fs::path(repo_path).lexically_normal();
    const fs::path path = normal.has_filename() ? normal : normal.parent_path();
    const bool existed = fs::exists(path);
    if (existed) {
        require_empty_directory(path);
    }
    const UniqueDirectory staging(
        existed ? path : path.parent_path(),
        STAGING_PREFIX);
    const std::string staging_name = staging.path().filename().string();

    const auto apply = [&](const SyncAction &action) {
        try {
            apply_action(staging.path().string(), action, true);
        } catch (const Cancelled &) {
            throw;
        } catch (const std::exception &e) {
            throw std::runtime_error(
                boost::algorithm::replace_all_copy(
                    std::string(e.what()),
                    existed ? "/" + staging_name : staging_name,
                    existed ? "" : path.filename().string()));
        }
    };
    apply(actions.front());
    std::string failure;
    try {
        std::ranges::for_each(actions | std::views::drop(1), apply);
    } catch (const Cancelled &) {
        throw;
    } catch (const std::exception &e) {
        failure = e.what();
    }
    if (existed) {
        fill_directory(staging.path(), path);
    } else {
        move_into_place(staging.path(), path);
    }
    if (!failure.empty()) {
        throw std::runtime_error(failure);
    }
}
