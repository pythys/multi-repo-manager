#include "vcs/git_manager.hpp"
#include "core/tree.hpp"
#include "util/cancellation.hpp"
#include "util/constants.hpp"
#include "vcs/git_connection.hpp"
#include "vcs/git_resource.hpp"
#include "vcs/git_status.hpp"
#include "vcs/git_worktree.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <git2.h>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

constexpr unsigned int DELETED_STATUS =
    static_cast<unsigned int>(GIT_STATUS_INDEX_DELETED) |
    static_cast<unsigned int>(GIT_STATUS_WT_DELETED);

class RemoteNames {
    git_strarray names_{};

  public:
    RemoteNames() = default;
    ~RemoteNames() {
        git_strarray_dispose(&names_);
    }
    RemoteNames(const RemoteNames &) = delete;
    RemoteNames &operator=(const RemoteNames &) = delete;
    git_strarray *get() {
        return &names_;
    }
    std::span<char *const> values() const {
        return {names_.strings, names_.count};
    }
};

git_oid lookup_ref_oid(git_repository *repo, const char *ref_name) {
    GitReference ref;
    check_error(
        git_reference_lookup(ref.get_address(), repo, ref_name),
        "Failed to lookup reference " + std::string(ref_name));

    const git_oid *target = git_reference_target(ref.get());
    if (target != nullptr) {
        return *target;
    }

    GitReference resolved;
    check_error(
        git_reference_resolve(resolved.get_address(), ref.get()),
        "Failed to resolve symbolic reference " + std::string(ref_name));

    target = git_reference_target(resolved.get());
    if (target == nullptr) {
        throw std::runtime_error(
            "Failed to resolve target oid for reference " +
            std::string(ref_name));
    }
    return *target;
}

git_oid lookup_revision_oid(
    git_repository *repo,
    const std::string &path,
    const std::string &revision) {
    GitObject object;
    check_error(
        git_revparse_single(object.get_address(), repo, revision.c_str()),
        "Failed to lookup " + revision + " in " + path);
    return *git_object_id(object.get());
}

std::optional<git_oid> fetch_tip(
    git_repository *repo,
    const std::string &path,
    const std::string &remote_name,
    const std::string &branch) {
    GitRemote remote;
    check_error(
        git_remote_lookup(remote.get_address(), repo, remote_name.c_str()),
        "Failed to lookup remote in " + path);

    const std::string source_ref = std::string(BRANCH_PREFIX) + branch;
    const StringArray refspecs(
        {"+" + source_ref + ":refs/remotes/" + remote_name + "/" + branch});

    git_fetch_options fetch_opts;
    git_fetch_options_init(&fetch_opts, GIT_FETCH_OPTIONS_VERSION);
    Connection connection;
    fetch_opts.callbacks = fetch_callbacks(&connection);
    check_connection(
        git_remote_fetch(remote.get(), refspecs.get(), &fetch_opts, nullptr),
        connection,
        "Failed to fetch remote in " + path);
    throw_if_cancelled();

    const git_remote_head **heads = nullptr;
    size_t count = 0;
    check_error(
        git_remote_ls(&heads, &count, remote.get()),
        "Failed to list remote branches in " + path);
    for (const git_remote_head *head : std::span(heads, count)) {
        if (head->name == source_ref) {
            return head->oid;
        }
    }
    return std::nullopt;
}

git_oid require_tip(
    git_repository *repo,
    const std::string &path,
    const std::string &remote_name,
    const std::string &branch) {
    const auto tip = fetch_tip(repo, path, remote_name, branch);
    if (!tip) {
        throw std::runtime_error(
            "Missing remote branch " + remote_name + "/" + branch + " in " +
            path);
    }
    return *tip;
}

void check_readable(const std::filesystem::path &file) {
    std::error_code ec;
    const bool missing = std::filesystem::status(file, ec).type() ==
                         std::filesystem::file_type::not_found;
    if (!missing && !std::ifstream(file).is_open()) {
        throw std::runtime_error("Failed to read " + file.string());
    }
}

std::string
read_remote_url(const git_config *config, const std::string &remote_name) {
    const std::string key = "remote." + remote_name + ".url";
    const char *url = nullptr;
    const int code = git_config_get_string(&url, config, key.c_str());
    if (code == GIT_ENOTFOUND) {
        return "";
    }
    check_error(code, "Failed to read " + key);
    return url;
}

bool is_behind_broken_symlink(std::filesystem::path path) {
    std::error_code ec;
    for (; path.has_relative_path(); path = path.parent_path()) {
        if (std::filesystem::is_symlink(path, ec) &&
            !std::filesystem::exists(path, ec)) {
            return true;
        }
    }
    return false;
}

bool is_damaged_bare_repo(const std::filesystem::path &path) {
    constexpr std::array ENTRIES{"HEAD", "objects", "refs"};
    return std::ranges::count_if(ENTRIES, [&](const char *entry) {
               std::error_code ec;
               return std::filesystem::exists(path / entry, ec);
           }) > 1;
}

bool may_hold_repo(const std::filesystem::path &path) {
    const std::filesystem::path git_dir = path / ".git";
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(git_dir, ec);
    if (status.type() == std::filesystem::file_type::not_found) {
        return is_behind_broken_symlink(path) || is_damaged_bare_repo(path);
    }
    if (!std::filesystem::is_directory(status)) {
        return true;
    }
    const std::filesystem::directory_iterator entries(git_dir, ec);
    return ec || entries != std::filesystem::directory_iterator{};
}

void collect_object_directories(
    const std::filesystem::path &objects,
    std::vector<std::string> &paths) {
    const auto resolved = std::filesystem::weakly_canonical(objects);
    if (std::ranges::find(paths, resolved.string()) != paths.end()) {
        return;
    }
    paths.push_back(resolved.string());
    const auto alternates_path = resolved / "info" / "alternates";
    check_readable(alternates_path);
    std::ifstream alternates(alternates_path);
    std::string line;
    while (std::getline(alternates, line)) {
        if (!line.empty() && !line.starts_with('#')) {
            collect_object_directories(resolved / line, paths);
        }
    }
}

void check_no_operation(git_repository *repo, const std::string &path) {
    if (git_repository_state(repo) != GIT_REPOSITORY_STATE_NONE) {
        throw std::runtime_error(
            "A merge or similar operation is in progress in " + path);
    }
}

void check_detached_commits(git_repository *repo, const std::string &path) {
    if (git_repository_head_detached(repo) != 1) {
        return;
    }
    const std::string failure = "Failed to walk commits in " + path;
    GitRevwalk walk;
    check_error(git_revwalk_new(walk.get_address(), repo), failure);
    check_error(git_revwalk_push_head(walk.get()), failure);
    for (const char *refs : {"heads", "tags", "remotes"}) {
        check_error(git_revwalk_hide_glob(walk.get(), refs), failure);
    }
    git_oid commit;
    const int code = git_revwalk_next(&commit, walk.get());
    if (code != GIT_ITEROVER) {
        check_error(code, failure);
        throw std::runtime_error(
            "Detached HEAD has commits that no branch, tag or remote contains "
            "in " +
            path);
    }
}

void checkout_ref(
    git_repository *repo,
    const std::string &destination,
    const std::string &ref) {
    GitObject target;
    if (git_revparse_single(target.get_address(), repo, ref.c_str()) != 0) {
        const std::string remote_ref = "origin/" + ref;
        check_error(
            git_revparse_single(target.get_address(), repo, remote_ref.c_str()),
            "Failed to resolve ref '" + ref + "' in " + destination);
    }

    GitObject tree;
    check_error(
        git_object_peel(tree.get_address(), target.get(), GIT_OBJECT_TREE),
        "Failed to peel ref '" + ref + "' in " + destination);

    git_checkout_options checkout_opts;
    git_checkout_options_init(&checkout_opts, GIT_CHECKOUT_OPTIONS_VERSION);
    checkout_opts.checkout_strategy = GIT_CHECKOUT_FORCE;
    check_error(
        git_checkout_tree(repo, tree.get(), &checkout_opts),
        "Failed to checkout ref '" + ref + "' in " + destination);

    GitObject commit;
    check_error(
        git_object_peel(commit.get_address(), target.get(), GIT_OBJECT_COMMIT),
        "Failed to peel ref '" + ref + "' to commit in " + destination);
    check_error(
        git_repository_set_head_detached(repo, git_object_id(commit.get())),
        "Failed to set HEAD to ref '" + ref + "' in " + destination);
}

} // namespace

void GitManager::set_server_timeout(int seconds) {
    constexpr int MILLISECONDS = 1000;
    const int timeout =
        std::min(seconds, std::numeric_limits<int>::max() / MILLISECONDS) *
        MILLISECONDS;
    for (const int option : {
             GIT_OPT_SET_SERVER_CONNECT_TIMEOUT,
             GIT_OPT_SET_SERVER_TIMEOUT,
         }) {
        check_error(
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
            git_libgit2_opts(option, timeout),
            "Failed to set the server timeout");
    }
}

bool GitManager::is_repo(const std::string &path) {
    GitRepository repo;
    const int code = git_repository_open(repo.get_address(), path.c_str());
    if (code == GIT_ENOTFOUND && !may_hold_repo(path)) {
        return false;
    }
    check_error(code, "Failed to open repository in " + path);
    return true;
}

void GitManager::init(const std::string &path, const std::string &branch) {
    git_repository_init_options opts;
    check_error(
        git_repository_init_options_init(
            &opts,
            GIT_REPOSITORY_INIT_OPTIONS_VERSION),
        "Failed to initialize git init options");

    opts.flags = GIT_REPOSITORY_INIT_MKPATH;
    opts.initial_head = branch.c_str();

    GitRepository repo;
    check_error(
        git_repository_init_ext(repo.get_address(), path.c_str(), &opts),
        "Failed to initialize repository in " + path);
}

void GitManager::clone(
    const std::string &source,
    const std::string &destination,
    int depth,
    const std::string &ref) {
    GitRepository repo;
    git_clone_options clone_opts;
    git_clone_options_init(&clone_opts, GIT_CLONE_OPTIONS_VERSION);
    clone_opts.bare = 0;

    git_checkout_options checkout_opts;
    git_checkout_options_init(&checkout_opts, GIT_CHECKOUT_OPTIONS_VERSION);
    checkout_opts.checkout_strategy = GIT_CHECKOUT_SAFE;
    clone_opts.checkout_opts = checkout_opts;

    git_fetch_options fetch_opts;
    git_fetch_options_init(&fetch_opts, GIT_FETCH_OPTIONS_VERSION);
    if (depth > 0) {
        fetch_opts.depth = depth;
    }
    Connection connection;
    fetch_opts.callbacks = fetch_callbacks(&connection);
    clone_opts.fetch_opts = fetch_opts;

    check_connection(
        git_clone(
            repo.get_address(),
            source.c_str(),
            destination.c_str(),
            &clone_opts),
        connection,
        "Failed to clone repository in " + destination);

    if (!ref.empty()) {
        checkout_ref(repo.get(), destination, ref);
    }
}

void GitManager::add_remote(const std::string &path, const Remote &remote) {
    const GitRepository repo(open_repository(path));

    GitRemote gremote;
    check_error(
        git_remote_create(
            gremote.get_address(),
            repo.get(),
            remote.name.c_str(),
            remote.url.c_str()),
        "Failed to add remote in " + path);
}

void GitManager::remove_remote(const std::string &path, const Remote &remote) {
    const GitRepository repo(open_repository(path));

    check_error(
        git_remote_delete(repo.get(), remote.name.c_str()),
        "Failed to remove remote in " + path);
}

void GitManager::set_remote_url(const std::string &path, const Remote &remote) {
    const GitRepository repo(open_repository(path));

    check_error(
        git_remote_set_url(repo.get(), remote.name.c_str(), remote.url.c_str()),
        "Failed to set remote URL in " + path);
}

std::vector<std::string>
GitManager::get_history_paths(const std::string &path) {
    const GitRepository repo(open_repository(path));
    const std::filesystem::path common = git_repository_commondir(repo.get());
    std::vector<std::string> paths = {
        std::filesystem::weakly_canonical(git_repository_path(repo.get()))
            .string(),
        std::filesystem::weakly_canonical(common).string(),
    };
    collect_object_directories(common / "objects", paths);
    return paths;
}

std::vector<Remote> GitManager::get_remotes(const std::string &path) {
    const GitRepository repo(open_repository(path));

    check_readable(
        std::filesystem::path(git_repository_commondir(repo.get())) / "config");

    RemoteNames names;
    check_error(
        git_remote_list(names.get(), repo.get()),
        "Failed to list remotes in " + path);
    GitConfig config;
    check_error(
        git_repository_config_snapshot(config.get_address(), repo.get()),
        "Failed to read config in " + path);

    std::vector<Remote> remotes;
    for (const char *name : names.values()) {
        remotes.push_back(
            {.name = name, .url = read_remote_url(config.get(), name)});
    }
    std::ranges::sort(remotes, [](const Remote &lhs, const Remote &rhs) {
        if (lhs.name != rhs.name) {
            return lhs.name < rhs.name;
        }
        return lhs.url < rhs.url;
    });
    return remotes;
}

void GitManager::add_branch(const std::string &path, const Branch &branch) {
    const GitRepository repo(open_repository(path));

    if (branch.remote.empty()) {
        throw std::runtime_error("Branch remote is missing for " + branch.name);
    }

    const std::string remote_ref_name =
        "refs/remotes/" + branch.remote + "/" + branch.name;
    GitReference remote_ref;
    check_error(
        git_reference_lookup(
            remote_ref.get_address(),
            repo.get(),
            remote_ref_name.c_str()),
        "Failed to lookup remote branch in " + path);

    const git_oid *target_oid = git_reference_target(remote_ref.get());
    if (!target_oid) {
        throw std::runtime_error("Remote branch target not found in " + path);
    }

    GitCommit target_commit;
    check_error(
        git_commit_lookup(target_commit.get_address(), repo.get(), target_oid),
        "Failed to lookup target commit in " + path);

    GitReference new_branch;
    check_error(
        git_branch_create(
            new_branch.get_address(),
            repo.get(),
            branch.name.c_str(),
            target_commit.get(),
            0),
        "Failed to create branch in " + path);

    const std::string upstream_name = branch.remote + "/" + branch.name;
    check_error(
        git_branch_set_upstream(new_branch.get(), upstream_name.c_str()),
        "Failed to set branch upstream in " + path);
}

void GitManager::remove_branch(const std::string &path, const Branch &branch) {
    const GitRepository repo(open_repository(path));

    GitReference branch_ref;
    const int lookup_code = git_branch_lookup(
        branch_ref.get_address(),
        repo.get(),
        branch.name.c_str(),
        GIT_BRANCH_LOCAL);
    if (lookup_code == GIT_ENOTFOUND) {
        return;
    }
    check_error(lookup_code, "Failed to lookup branch in " + path);

    const int is_head = git_branch_is_head(branch_ref.get());
    check_error(
        is_head < 0 ? is_head : 0,
        "Failed to check if branch is HEAD in " + path);
    if (is_head == 1) {
        return;
    }

    check_error(
        git_branch_delete(branch_ref.get()),
        "Failed to delete branch in " + path);
}

bool GitManager::set_branch_upstream(
    const std::string &path,
    const std::string &branch_name,
    const std::string &remote_name) {
    const GitRepository repo(open_repository(path));

    GitReference branch_ref;
    check_error(
        git_branch_lookup(
            branch_ref.get_address(),
            repo.get(),
            branch_name.c_str(),
            GIT_BRANCH_LOCAL),
        "Failed to lookup branch in " + path);

    const std::string upstream_name = remote_name + "/" + branch_name;
    const std::string remote_ref_name =
        "refs/remotes/" + remote_name + "/" + branch_name;

    GitReference remote_ref;
    int lookup_code = git_reference_lookup(
        remote_ref.get_address(),
        repo.get(),
        remote_ref_name.c_str());

    if (lookup_code == GIT_ENOTFOUND) {
        require_tip(repo.get(), path, remote_name, branch_name);
        lookup_code = git_reference_lookup(
            remote_ref.get_address(),
            repo.get(),
            remote_ref_name.c_str());
    }
    check_error(lookup_code, "Failed to lookup remote ref in " + path);

    check_error(
        git_branch_set_upstream(branch_ref.get(), upstream_name.c_str()),
        "Failed to set branch upstream in " + path);

    return true;
}

std::vector<Branch> GitManager::get_branches(const std::string &path) {
    auto branches = get_local_branches(path);
    std::erase_if(branches, [](const Branch &branch) {
        return branch.remote.empty();
    });
    return branches;
}

std::vector<Branch> GitManager::get_local_branches(const std::string &path) {
    const GitRepository repo(open_repository(path));
    GitBranchIterator branch_iter;
    check_error(
        git_branch_iterator_new(
            branch_iter.get_address(),
            repo.get(),
            GIT_BRANCH_LOCAL),
        "Failed to create branch iterator in " + path);
    std::vector<Branch> branches;
    while (true) {
        GitReference next_branch;
        git_branch_t branch_type = GIT_BRANCH_LOCAL;
        const int code = git_branch_next(
            next_branch.get_address(),
            &branch_type,
            branch_iter.get());
        if (code == GIT_ITEROVER) {
            break;
        }
        if (code != 0) {
            check_error(code, "Failed to iterate branches in " + path);
        }
        const char *name = nullptr;
        check_error(
            git_branch_name(&name, next_branch.get()),
            "Failed to get branch name in " + path);
        const std::string branch_name(name);
        GitBuffer remote_name_buf;
        const char *next_ref = git_reference_name(next_branch.get());
        const int rcode = git_branch_upstream_remote(
            remote_name_buf.get(),
            repo.get(),
            next_ref);
        const std::string remote_name =
            rcode == 0 ? remote_name_buf.get_ptr() : "";
        const int is_head_result = git_branch_is_head(next_branch.get());
        check_error(
            is_head_result < 0 ? is_head_result : 0,
            "Failed to check if branch is HEAD in " + path);
        const bool is_current = is_head_result == 1;
        branches.push_back(
            Branch{
                .name = branch_name,
                .remote = remote_name,
                .is_current = is_current,
            });
    }
    std::ranges::sort(branches, [](const Branch &lhs, const Branch &rhs) {
        if (lhs.name != rhs.name) {
            return lhs.name < rhs.name;
        }
        return lhs.remote < rhs.remote;
    });
    return branches;
}

void GitManager::check_tracked_branches(const std::string &path) {
    const GitRepository repo(open_repository(path));
    GitConfig config;
    check_error(
        git_repository_config_snapshot(config.get_address(), repo.get()),
        "Failed to read config in " + path);
    GitConfigIterator entries;
    check_error(
        git_config_iterator_glob_new(
            entries.get_address(),
            config.get(),
            "^branch\\..*\\.remote$"),
        "Failed to list tracked branches in " + path);

    while (true) {
        git_config_entry *entry = nullptr;
        const int next = git_config_next(&entry, entries.get());
        if (next == GIT_ITEROVER) {
            break;
        }
        check_error(next, "Failed to list tracked branches in " + path);

        const std::string key = entry->name;
        const std::size_t begin = key.find('.') + 1;
        const std::string branch = key.substr(begin, key.rfind('.') - begin);
        const std::string ref = std::string(BRANCH_PREFIX) + branch;
        GitReference reference;
        const int code = git_reference_lookup(
            reference.get_address(),
            repo.get(),
            ref.c_str());
        if (code != GIT_ENOTFOUND && code != GIT_EINVALIDSPEC) {
            check_error(code, "Failed to read " + ref);
        }
    }
}

bool GitManager::branch_exists(
    const std::string &path,
    const std::string &branch_name) {
    const GitRepository repo(open_repository(path));

    GitReference branch_ref;
    const int lookup_code = git_branch_lookup(
        branch_ref.get_address(),
        repo.get(),
        branch_name.c_str(),
        GIT_BRANCH_LOCAL);
    if (lookup_code == GIT_ENOTFOUND) {
        return false;
    }
    check_error(lookup_code, "Failed to lookup branch in " + path);
    return true;
}

void GitManager::switch_branch(
    const std::string &path,
    const std::string &branch_name) {
    const GitRepository repo(open_repository(path));
    GitReference branch_ref;
    const int lookup_code = git_branch_lookup(
        branch_ref.get_address(),
        repo.get(),
        branch_name.c_str(),
        GIT_BRANCH_LOCAL);
    if (lookup_code == GIT_ENOTFOUND) {
        throw std::runtime_error(
            "Missing branch " + branch_name + " in " + path);
    }
    check_error(lookup_code, "Failed to lookup branch in " + path);
    check_no_operation(repo.get(), path);
    check_detached_commits(repo.get(), path);
    if (git_branch_is_head(branch_ref.get()) != 1 &&
        git_branch_is_checked_out(branch_ref.get()) == 1) {
        throw std::runtime_error(
            "Branch " + branch_name +
            " is checked out in another worktree of " + path);
    }
    const git_oid target =
        lookup_ref_oid(repo.get(), git_reference_name(branch_ref.get()));
    GitIndex index;
    check_error(
        git_repository_index(index.get_address(), repo.get()),
        "Failed to open index in " + path);
    git_oid head{};
    const bool has_files =
        git_index_entrycount(index.get()) > 0 &&
        git_reference_name_to_id(&head, repo.get(), "HEAD") == 0;
    GitDiff diff;
    diff_commits(repo.get(), path, has_files ? &head : nullptr, target, diff);
    advance_worktree(repo.get(), path, target, diff.get(), DELETED_STATUS);
    check_error(
        git_repository_set_head(
            repo.get(),
            git_reference_name(branch_ref.get())),
        "Failed to set HEAD in " + path);
}

void GitManager::reset_hard(
    const std::string &path,
    const std::string &revision) {
    const GitRepository repo(open_repository(path));
    GitObject target;
    check_error(
        git_revparse_single(target.get_address(), repo.get(), revision.c_str()),
        "Failed to lookup " + revision + " in " + path);
    check_error(
        git_reset(repo.get(), target.get(), GIT_RESET_HARD, nullptr),
        "Failed to reset to " + revision + " in " + path);
}

std::optional<std::string> GitManager::fetch_branch(
    const std::string &path,
    const std::string &remote_name,
    const std::string &branch) {
    const GitRepository repo(open_repository(path));
    const auto tip = fetch_tip(repo.get(), path, remote_name, branch);
    if (!tip) {
        return std::nullopt;
    }
    std::array<char, GIT_OID_HEXSZ + 1> text{};
    return git_oid_tostr(text.data(), text.size(), &*tip);
}

std::vector<std::string> GitManager::fast_forward(const std::string &path) {
    const GitRepository repo(open_repository(path));
    GitReference head;
    check_error(
        git_repository_head(head.get_address(), repo.get()),
        "Failed to retrieve HEAD in " + path);
    const char *head_name = git_reference_name(head.get());
    GitBuffer remote;
    GitBuffer upstream;
    check_error(
        git_branch_upstream_remote(remote.get(), repo.get(), head_name),
        "Failed to lookup upstream remote in " + path);
    check_error(
        git_branch_upstream_merge(upstream.get(), repo.get(), head_name),
        "Failed to lookup upstream branch in " + path);
    const std::string remote_name = remote.get_ptr();
    const std::string branch =
        std::string(upstream.get_ptr()).substr(BRANCH_PREFIX.size());
    const std::string label = remote_name + "/" + branch;

    const git_oid target = require_tip(repo.get(), path, remote_name, branch);

    GitTransaction transaction;
    check_error(
        git_transaction_new(transaction.get_address(), repo.get()),
        "Failed to create transaction in " + path);
    check_error(
        git_transaction_lock_ref(transaction.get(), head_name),
        "Failed to lock branch in " + path);
    const git_oid local = lookup_ref_oid(repo.get(), head_name);

    size_t ahead = 0;
    size_t behind = 0;
    check_error(
        git_graph_ahead_behind(&ahead, &behind, repo.get(), &local, &target),
        "Failed to compare branches in " + path);
    if (behind == 0) {
        return {
            ahead == 0 ? "Already up to date"
                       : "Ahead of " + label + " by " + std::to_string(ahead),
        };
    }
    if (ahead > 0) {
        throw std::runtime_error(
            "Diverged from " + label + ": " + std::to_string(ahead) +
            " ahead, " + std::to_string(behind) + " behind");
    }
    check_no_operation(repo.get(), path);

    GitDiff diff;
    diff_commits(repo.get(), path, &local, target, diff);
    const auto summary = summarize_advance(path, local, target, diff.get());
    advance_worktree(repo.get(), path, target, diff.get());
    check_error(
        git_transaction_set_target(
            transaction.get(),
            head_name,
            &target,
            nullptr,
            "mrm: fast-forward"),
        "Failed to fast-forward branch in " + path);
    check_error(
        git_transaction_commit(transaction.get()),
        "Failed to fast-forward branch in " + path);
    return summary;
}

void GitManager::push(
    const std::string &path,
    const std::string &remote_name,
    const std::string &source,
    const std::string &remote_branch) {
    const GitRepository repo(open_repository(path));

    GitRemote remote;
    check_error(
        git_remote_lookup(
            remote.get_address(),
            repo.get(),
            remote_name.c_str()),
        "Failed to lookup remote in " + path);

    const StringArray refspecs(
        {source + ":" + std::string(BRANCH_PREFIX) + remote_branch});

    git_push_options push_opts;
    git_push_options_init(&push_opts, GIT_PUSH_OPTIONS_VERSION);
    Connection connection;
    push_opts.callbacks = push_callbacks(&connection);
    check_connection(
        git_remote_push(remote.get(), refspecs.get(), &push_opts),
        connection,
        "Failed to push reference in " + path);
}

BranchSyncState GitManager::compare_branches(
    const std::string &path,
    const std::string &source,
    const std::string &target) {
    const GitRepository repo(open_repository(path));

    const git_oid source_oid = lookup_revision_oid(repo.get(), path, source);
    const git_oid target_oid = lookup_revision_oid(repo.get(), path, target);

    size_t source_ahead_count = 0;
    size_t source_behind_count = 0;
    check_error(
        git_graph_ahead_behind(
            &source_ahead_count,
            &source_behind_count,
            repo.get(),
            &source_oid,
            &target_oid),
        "Failed to compare branches in " + path);

    if (source_ahead_count == 0 && source_behind_count == 0) {
        return BranchSyncState::UP_TO_DATE;
    }
    if (source_ahead_count == 0 && source_behind_count > 0) {
        return BranchSyncState::TARGET_AHEAD;
    }
    if (source_ahead_count > 0 && source_behind_count > 0) {
        return BranchSyncState::DIVERGED;
    }
    return BranchSyncState::SOURCE_AHEAD;
}

RepoStatus GitManager::get_status(const std::string &path) {
    const GitRepository repo(open_repository(path));

    git_status_options status_opts;
    git_status_options_init(&status_opts, GIT_STATUS_OPTIONS_VERSION);
    status_opts.show = GIT_STATUS_SHOW_INDEX_AND_WORKDIR;
    status_opts.flags =
        static_cast<unsigned int>(GIT_STATUS_OPT_INCLUDE_UNTRACKED) |
        static_cast<unsigned int>(GIT_STATUS_OPT_RENAMES_HEAD_TO_INDEX) |
        static_cast<unsigned int>(GIT_STATUS_OPT_RENAMES_INDEX_TO_WORKDIR);

    GitStatusList status_list;
    check_error(
        git_status_list_new(
            status_list.get_address(),
            repo.get(),
            &status_opts),
        "Failed to retrieve status in " + path);

    const size_t count = git_status_list_entrycount(status_list.get());
    RepoStatus result;
    result.has_changes = count > 0;
    for (size_t i = 0; i < count; ++i) {
        const git_status_entry *entry =
            git_status_byindex(status_list.get(), i);
        if (!entry) {
            continue;
        }
        append_status_lines(*entry, result.messages);
    }

    if (result.messages.empty()) {
        result.messages.emplace_back("No changes detected");
    }
    return result;
}
