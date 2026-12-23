#include "vcs/git_worktree.hpp"
#include "vcs/git_resource.hpp"
#include <array>
#include <cstddef>
#include <filesystem>
#include <git2.h>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr size_t SHORT_COMMIT_HASH_LENGTH = 7;

std::string short_id(const git_oid &oid) {
    std::array<char, SHORT_COMMIT_HASH_LENGTH + 1> text{};
    return git_oid_tostr(text.data(), text.size(), &oid);
}

void lookup_tree(
    git_repository *repo,
    const std::string &path,
    const git_oid &commit_oid,
    GitTree &tree) {
    GitCommit commit;
    check_error(
        git_commit_lookup(commit.get_address(), repo, &commit_oid),
        "Failed to lookup commit in " + path);
    check_error(
        git_commit_tree(tree.get_address(), commit.get()),
        "Failed to lookup tree in " + path);
}

std::vector<std::string> blocked_directories(
    const std::filesystem::path &worktree,
    const std::set<std::string> &incoming_paths) {
    std::set<std::filesystem::path> directories;
    for (const auto &name : incoming_paths) {
        for (auto parent = std::filesystem::path(name).parent_path();
             !parent.empty() && directories.insert(parent).second;
             parent = parent.parent_path()) {
        }
    }
    std::vector<std::string> blocked;
    for (const auto &directory : directories) {
        const auto status =
            std::filesystem::symlink_status(worktree / directory);
        if (std::filesystem::exists(status) &&
            !incoming_paths.contains(directory.generic_string()) &&
            (!std::filesystem::is_directory(status) ||
             std::filesystem::exists(worktree / directory / ".git"))) {
            blocked.push_back(directory.generic_string());
        }
    }
    return blocked;
}

std::vector<std::string> changed_files(
    git_repository *repo,
    const std::string &path,
    const StringArray &incoming_paths,
    unsigned int harmless_status) {
    git_status_options options;
    git_status_options_init(&options, GIT_STATUS_OPTIONS_VERSION);
    options.flags =
        static_cast<unsigned int>(GIT_STATUS_OPT_INCLUDE_UNTRACKED) |
        static_cast<unsigned int>(GIT_STATUS_OPT_RECURSE_UNTRACKED_DIRS) |
        static_cast<unsigned int>(GIT_STATUS_OPT_INCLUDE_IGNORED) |
        static_cast<unsigned int>(GIT_STATUS_OPT_RECURSE_IGNORED_DIRS) |
        static_cast<unsigned int>(GIT_STATUS_OPT_DISABLE_PATHSPEC_MATCH);
    options.pathspec = *incoming_paths.get();
    GitStatusList statuses;
    check_error(
        git_status_list_new(statuses.get_address(), repo, &options),
        "Failed to retrieve status in " + path);

    std::vector<std::string> changed;
    const size_t count = git_status_list_entrycount(statuses.get());
    for (size_t i = 0; i < count; ++i) {
        const git_status_entry *entry = git_status_byindex(statuses.get(), i);
        const git_diff_delta *worktree = entry->index_to_workdir;
        const bool only_submodule_moved =
            entry->head_to_index == nullptr && worktree != nullptr &&
            worktree->old_file.mode == GIT_FILEMODE_COMMIT &&
            worktree->new_file.mode == GIT_FILEMODE_COMMIT;
        const bool harmful = (entry->status & ~harmless_status) != 0;
        if (harmful && !only_submodule_moved) {
            changed.emplace_back(
                (worktree ? worktree : entry->head_to_index)->old_file.path);
        }
    }
    return changed;
}

void check_nothing_overwritten(
    git_repository *repo,
    const std::string &path,
    const std::set<std::string> &incoming_paths,
    unsigned int harmless_status) {
    auto conflicts = blocked_directories(path, incoming_paths);
    const auto changed = changed_files(
        repo,
        path,
        StringArray({incoming_paths.begin(), incoming_paths.end()}),
        harmless_status);
    conflicts.insert(conflicts.end(), changed.begin(), changed.end());
    if (conflicts.empty()) {
        return;
    }
    std::string message = "Incoming changes would overwrite local files:";
    for (const auto &conflict : conflicts) {
        message += " " + conflict;
    }
    throw std::runtime_error(message);
}

} // namespace

void diff_commits(
    git_repository *repo,
    const std::string &path,
    const git_oid *from,
    const git_oid &to,
    GitDiff &diff) {
    GitTree old_tree;
    GitTree new_tree;
    if (from != nullptr) {
        lookup_tree(repo, path, *from, old_tree);
    }
    lookup_tree(repo, path, to, new_tree);
    git_diff_options options;
    git_diff_options_init(&options, GIT_DIFF_OPTIONS_VERSION);
    options.flags = GIT_DIFF_INCLUDE_TYPECHANGE;
    check_error(
        git_diff_tree_to_tree(
            diff.get_address(),
            repo,
            old_tree.get(),
            new_tree.get(),
            &options),
        "Failed to create diff in " + path);
}

std::vector<std::string> summarize_advance(
    const std::string &path,
    const git_oid &from,
    const git_oid &to,
    git_diff *diff) {
    GitDiffStats stats;
    check_error(
        git_diff_get_stats(stats.get_address(), diff),
        "Failed to get diff stats in " + path);
    const auto counted = [](size_t count, const std::string &noun) {
        return std::to_string(count) + " " + noun + (count == 1 ? "" : "s");
    };
    std::vector<std::string> lines = {
        "Updating " + short_id(from) + ".." + short_id(to),
    };
    const size_t files = git_diff_stats_files_changed(stats.get());
    if (files > 0) {
        lines.push_back(
            " " + counted(files, "file") + " changed, " +
            counted(git_diff_stats_insertions(stats.get()), "insertion") +
            "(+), " +
            counted(git_diff_stats_deletions(stats.get()), "deletion") + "(-)");
    }
    return lines;
}

void advance_worktree(
    git_repository *repo,
    const std::string &path,
    const git_oid &to,
    git_diff *diff,
    unsigned int harmless_status) {
    std::set<std::string> paths;
    std::vector<std::string> removed_submodules;
    const size_t count = git_diff_num_deltas(diff);
    for (size_t i = 0; i < count; ++i) {
        const git_diff_delta *delta = git_diff_get_delta(diff, i);
        const std::string name = delta->old_file.path;
        const auto directory = std::filesystem::path(path) / name;
        if (delta->old_file.mode != GIT_FILEMODE_COMMIT ||
            delta->new_file.mode == GIT_FILEMODE_COMMIT ||
            !std::filesystem::exists(directory) ||
            std::filesystem::is_empty(directory)) {
            paths.insert(name);
        } else if (delta->status == GIT_DELTA_DELETED) {
            removed_submodules.push_back(name);
        } else {
            throw std::runtime_error("Submodule would be replaced: " + name);
        }
    }

    GitIndex index;
    check_error(
        git_repository_index(index.get_address(), repo),
        "Failed to open index in " + path);
    const std::string index_lock =
        std::string(git_index_path(index.get())) + ".lock";
    if (std::filesystem::exists(index_lock)) {
        throw std::runtime_error("Index is locked by " + index_lock);
    }

    if (!paths.empty()) {
        check_nothing_overwritten(repo, path, paths, harmless_status);
        const StringArray incoming_paths({paths.begin(), paths.end()});
        GitObject target;
        check_error(
            git_object_lookup(
                target.get_address(),
                repo,
                &to,
                GIT_OBJECT_COMMIT),
            "Failed to lookup commit in " + path);
        git_checkout_options options;
        git_checkout_options_init(&options, GIT_CHECKOUT_OPTIONS_VERSION);
        options.checkout_strategy =
            static_cast<unsigned int>(GIT_CHECKOUT_SAFE) |
            static_cast<unsigned int>(GIT_CHECKOUT_RECREATE_MISSING) |
            static_cast<unsigned int>(GIT_CHECKOUT_DONT_OVERWRITE_IGNORED) |
            static_cast<unsigned int>(GIT_CHECKOUT_DISABLE_PATHSPEC_MATCH);
        options.paths = *incoming_paths.get();
        check_error(
            git_checkout_tree(repo, target.get(), &options),
            "Failed to update working directory in " + path);
    }
    if (!removed_submodules.empty()) {
        for (const auto &name : removed_submodules) {
            check_error(
                git_index_remove_bypath(index.get(), name.c_str()),
                "Failed to remove submodule in " + path);
        }
        check_error(
            git_index_write(index.get()),
            "Failed to write index in " + path);
    }
}
