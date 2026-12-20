#include "vcs/git_manager.hpp"
#include "core/tree.hpp"
#include "util/constants.hpp"
#include "util/runtime.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <git2.h>
#include <git2/sys/errors.h>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr size_t SHORT_COMMIT_HASH_LENGTH = 7;

template <typename T, void (*free_resource)(T *)> class GitResource {
    T *resource_;

  public:
    explicit GitResource(T *resource = nullptr) : resource_(resource) {}
    ~GitResource() {
        free_resource(resource_);
    }
    T *get() const {
        return resource_;
    }
    T **get_address() {
        return &resource_;
    }
    void reset(T *resource = nullptr) {
        free_resource(resource_);
        resource_ = resource;
    }
    GitResource(const GitResource &) = delete;
    GitResource &operator=(const GitResource &) = delete;
};

constexpr unsigned int DELETED_STATUS =
    static_cast<unsigned int>(GIT_STATUS_INDEX_DELETED) |
    static_cast<unsigned int>(GIT_STATUS_WT_DELETED);

using GitObject = GitResource<git_object, git_object_free>;
using GitReference = GitResource<git_reference, git_reference_free>;
using GitRemote = GitResource<git_remote, git_remote_free>;
using GitRepository = GitResource<git_repository, git_repository_free>;
using GitCommit = GitResource<git_commit, git_commit_free>;
using GitSignature = GitResource<git_signature, git_signature_free>;
using GitRevwalk = GitResource<git_revwalk, git_revwalk_free>;
using GitStatusList = GitResource<git_status_list, git_status_list_free>;
using GitBranchIterator =
    GitResource<git_branch_iterator, git_branch_iterator_free>;
using GitConfig = GitResource<git_config, git_config_free>;
using GitConfigIterator =
    GitResource<git_config_iterator, git_config_iterator_free>;
using GitTree = GitResource<git_tree, git_tree_free>;
using GitIndex = GitResource<git_index, git_index_free>;
using GitTransaction = GitResource<git_transaction, git_transaction_free>;
using GitDiff = GitResource<git_diff, git_diff_free>;
using GitDiffStats = GitResource<git_diff_stats, git_diff_stats_free>;

class GitBuffer {
    git_buf buf_;

  public:
    GitBuffer() : buf_(GIT_BUF_INIT_CONST(NULL, 0)) {}
    ~GitBuffer() {
        git_buf_dispose(&buf_);
    }
    git_buf *get() {
        return &buf_;
    }
    const char *get_ptr() const {
        return buf_.ptr;
    }
};

class StringArray {
    std::vector<std::string> values_;
    std::vector<char *> pointers_;
    git_strarray array_{};

  public:
    explicit StringArray(std::vector<std::string> values)
        : values_(std::move(values)) {
        pointers_.reserve(values_.size());
        for (auto &value : values_) {
            pointers_.push_back(value.data());
        }
        array_ = {.strings = pointers_.data(), .count = pointers_.size()};
    }
    StringArray(const StringArray &) = delete;
    StringArray &operator=(const StringArray &) = delete;
    const git_strarray *get() const {
        return &array_;
    }
};

void check_error(int error_code, const std::string &message) {
    if (error_code != 0) {
        const git_error *err = git_error_last();
        throw std::runtime_error(
            message + ": " + (err ? err->message : "unknown error"));
    }
}

git_repository *open_repository(const std::string &path) {
    git_repository *repo = nullptr;
    check_error(
        git_repository_open(&repo, path.c_str()),
        "Failed to open repository in " + path);
    return repo;
}

void append_status_lines(
    const git_status_entry &entry,
    std::vector<std::string> &status_lines) {
    const git_diff_delta *head_to_index = entry.head_to_index;
    const git_diff_delta *index_to_workdir = entry.index_to_workdir;
    struct StatusRule {
        unsigned int flag;
        const char *label;
        const git_diff_delta *delta;
    };
    const std::array<StatusRule, 11> rules = {
        {
            {
                .flag = GIT_STATUS_INDEX_NEW,
                .label = "New file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_MODIFIED,
                .label = "Modified file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_DELETED,
                .label = "Deleted file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_RENAMED,
                .label = "Renamed file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_TYPECHANGE,
                .label = "Type-changed file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_WT_NEW,
                .label = "New file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_MODIFIED,
                .label = "Modified file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_DELETED,
                .label = "Deleted file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_RENAMED,
                .label = "Renamed file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_TYPECHANGE,
                .label = "Type-changed file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_CONFLICTED,
                .label = "Conflicted file: ",
                .delta = index_to_workdir,
            },
        },
    };
    for (const auto &rule : rules) {
        if (entry.status & rule.flag) {
            std::string path = "<unknown>";
            if (rule.delta) {
                if (rule.delta->new_file.path) {
                    path = rule.delta->new_file.path;
                } else if (rule.delta->old_file.path) {
                    path = rule.delta->old_file.path;
                }
            }
            status_lines.emplace_back(std::string(rule.label) + path);
        }
    }
}

std::vector<std::filesystem::path> discover_ssh_keys() {
    const auto home_dir = get_home_directory();
    if (!home_dir) {
        return {};
    }

    const std::filesystem::path ssh_dir = *home_dir / ".ssh";
    if (!std::filesystem::exists(ssh_dir)) {
        return {};
    }

    std::vector<std::filesystem::path> keys;
    try {
        for (const auto &entry : std::filesystem::directory_iterator(ssh_dir)) {
            const auto status = entry.symlink_status();
            if (!std::filesystem::is_regular_file(status) &&
                !std::filesystem::is_symlink(status)) {
                continue;
            }

            const auto &path = entry.path();
            const std::string filename = path.filename().string();
            if (filename == "config" || filename == "authorized_keys" ||
                filename.starts_with("known_hosts")) {
                continue;
            }

            if (path.extension() == ".pub") {
                continue;
            }

            keys.push_back(path);
        }
    } catch (const std::filesystem::filesystem_error &) {
        return {};
    }

    std::ranges::sort(keys);
    return keys;
}

const std::vector<std::filesystem::path> &cached_ssh_keys() {
    static const std::vector<std::filesystem::path> keys = discover_ssh_keys();
    return keys;
}

struct SshKeyCursor {
    std::vector<std::filesystem::path> keys;
    size_t next_index = 0;
};

struct TimeoutContext {
    explicit TimeoutContext(int timeout_seconds)
        : ssh_keys{.keys = cached_ssh_keys(), .next_index = 0},
          start_time(std::chrono::steady_clock::now()),
          timeout_duration(timeout_seconds), last_progress_time(start_time) {}

    SshKeyCursor ssh_keys;
    std::chrono::steady_clock::time_point start_time;
    std::chrono::seconds timeout_duration;
    std::chrono::steady_clock::time_point last_progress_time;
};

int credential_callback(
    git_credential **out,
    const char *url,
    const char *username_from_url,
    unsigned int allowed_types,
    void *payload) {
    (void)url;
    if (allowed_types & GIT_CREDENTIAL_SSH_KEY) {
        if (git_credential_ssh_key_from_agent(out, username_from_url) == 0) {
            return 0;
        }
        auto *context = static_cast<TimeoutContext *>(payload);
        if (!context) {
            return GIT_PASSTHROUGH;
        }
        auto *state = &context->ssh_keys;

        while (state->next_index < state->keys.size()) {
            const std::size_t key_index = state->next_index++;
            const std::filesystem::path private_key = state->keys.at(key_index);
            const std::filesystem::path public_key =
                private_key.string() + ".pub";
            const bool has_public_key = std::filesystem::exists(public_key);

            const char *publickey_path =
                has_public_key ? public_key.c_str() : nullptr;
            const int code = git_credential_ssh_key_new(
                out,
                username_from_url,
                publickey_path,
                private_key.c_str(),
                nullptr);
            if (code == 0) {
                return 0;
            }
        }
        return GIT_PASSTHROUGH;
    }
    return GIT_PASSTHROUGH;
}

int timeout_callback(const git_indexer_progress *stats, void *payload) {
    auto *context = static_cast<TimeoutContext *>(payload);
    if (!context || context->timeout_duration.count() == 0) {
        return 0;
    }

    const auto now = std::chrono::steady_clock::now();
    if (stats->received_objects > 0) {
        context->last_progress_time = now;
    }

    const auto since_progress = now - context->last_progress_time;
    if (since_progress > context->timeout_duration) {
        return GIT_EUSER;
    }
    return 0;
}

int rejected_push_callback(
    const char *ref_name,
    const char *rejection,
    void *payload) {
    (void)ref_name;
    (void)payload;
    if (rejection == nullptr) {
        return 0;
    }
    git_error_set_str(GIT_ERROR_NET, rejection);
    return GIT_EUSER;
}

git_remote_callbacks create_timeout_callbacks(TimeoutContext *context) {
    git_remote_callbacks callbacks;
    git_remote_init_callbacks(&callbacks, GIT_REMOTE_CALLBACKS_VERSION);
    callbacks.credentials = credential_callback;
    callbacks.transfer_progress = timeout_callback;
    callbacks.payload = context;
    return callbacks;
}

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
    const std::string &branch,
    int timeout) {
    GitRemote remote;
    check_error(
        git_remote_lookup(remote.get_address(), repo, remote_name.c_str()),
        "Failed to lookup remote in " + path);

    const std::string source_ref = std::string(BRANCH_PREFIX) + branch;
    const StringArray refspecs(
        {"+" + source_ref + ":refs/remotes/" + remote_name + "/" + branch});

    git_fetch_options fetch_opts;
    git_fetch_options_init(&fetch_opts, GIT_FETCH_OPTIONS_VERSION);
    TimeoutContext context(timeout > 0 ? timeout : 0);
    fetch_opts.callbacks = create_timeout_callbacks(&context);
    check_error(
        git_remote_fetch(remote.get(), refspecs.get(), &fetch_opts, nullptr),
        "Failed to fetch remote in " + path);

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
    const std::string &branch,
    int timeout) {
    const auto tip = fetch_tip(repo, path, remote_name, branch, timeout);
    if (!tip) {
        throw std::runtime_error(
            "Missing remote branch " + remote_name + "/" + branch + " in " +
            path);
    }
    return *tip;
}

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

void advance_worktree(
    git_repository *repo,
    const std::string &path,
    const git_oid &to,
    git_diff *diff,
    unsigned int harmless_status = 0) {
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

void collect_object_directories(
    const std::filesystem::path &objects,
    std::vector<std::string> &paths) {
    const auto resolved = std::filesystem::weakly_canonical(objects);
    if (std::ranges::find(paths, resolved.string()) != paths.end()) {
        return;
    }
    paths.push_back(resolved.string());
    std::ifstream alternates(resolved / "info" / "alternates");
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

bool GitManager::is_repo(const std::string &path) {
    const bool path_exists = std::filesystem::exists(path);
    if (!path_exists) {
        return false;
    }
    GitRepository repo;
    const int error_code =
        git_repository_open(repo.get_address(), path.c_str());
    return error_code == 0;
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

void GitManager::commit(const std::string &path, const std::string &message) {
    const GitRepository repo(open_repository(path));

    GitIndex index;
    check_error(
        git_repository_index(index.get_address(), repo.get()),
        "Failed to open index in " + path);
    check_error(
        git_index_add_all(
            index.get(),
            nullptr,
            GIT_INDEX_ADD_DEFAULT,
            nullptr,
            nullptr),
        "Failed to stage changes in " + path);
    check_error(
        git_index_write(index.get()),
        "Failed to write index in " + path);

    git_oid tree_oid;
    check_error(
        git_index_write_tree(&tree_oid, index.get()),
        "Failed to write tree in " + path);
    GitTree tree;
    check_error(
        git_tree_lookup(tree.get_address(), repo.get(), &tree_oid),
        "Failed to lookup tree in " + path);

    GitSignature signature;
    check_error(
        git_signature_now(signature.get_address(), "mrm", "noreply@localhost"),
        "Failed to create signature in " + path);

    git_oid parent_oid;
    const bool has_parent =
        git_reference_name_to_id(&parent_oid, repo.get(), "HEAD") == 0;
    GitCommit parent;
    std::vector<const git_commit *> parents;
    if (has_parent) {
        check_error(
            git_commit_lookup(parent.get_address(), repo.get(), &parent_oid),
            "Failed to lookup parent commit in " + path);
        parents.push_back(parent.get());
    }

    git_oid commit_oid;
    check_error(
        git_commit_create(
            &commit_oid,
            repo.get(),
            "HEAD",
            signature.get(),
            signature.get(),
            nullptr,
            message.c_str(),
            tree.get(),
            parents.size(),
            parents.data()),
        "Failed to create commit in " + path);
}

void GitManager::create_branch(
    const std::string &path,
    const std::string &branch_name) {
    const GitRepository repo(open_repository(path));

    git_oid head_oid;
    check_error(
        git_reference_name_to_id(&head_oid, repo.get(), "HEAD"),
        "Failed to resolve HEAD in " + path);
    GitCommit commit;
    check_error(
        git_commit_lookup(commit.get_address(), repo.get(), &head_oid),
        "Failed to lookup HEAD commit in " + path);
    GitReference branch_ref;
    check_error(
        git_branch_create(
            branch_ref.get_address(),
            repo.get(),
            branch_name.c_str(),
            commit.get(),
            0),
        "Failed to create branch in " + path);
}

void GitManager::clone(
    const std::string &source,
    const std::string &destination,
    int timeout,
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
    TimeoutContext context(timeout > 0 ? timeout : 0);
    fetch_opts.callbacks = create_timeout_callbacks(&context);
    clone_opts.fetch_opts = fetch_opts;

    check_error(
        git_clone(
            repo.get_address(),
            source.c_str(),
            destination.c_str(),
            &clone_opts),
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

    git_strarray remote_names;
    check_error(
        git_remote_list(&remote_names, repo.get()),
        "Failed to list remotes in " + path);

    std::vector<Remote> remotes;
    auto names = std::span(remote_names.strings, remote_names.count);
    for (const char *remote_name : names) {
        GitRemote remote;
        check_error(
            git_remote_lookup(remote.get_address(), repo.get(), remote_name),
            "Failed to lookup remote in " + path);

        Remote r;
        r.name = remote_name;
        r.url = git_remote_url(remote.get());
        remotes.push_back(r);
    }
    git_strarray_dispose(&remote_names);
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
    const std::string &remote_name,
    int timeout) {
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
        require_tip(repo.get(), path, remote_name, branch_name, timeout);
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
    const std::string &branch_name,
    SwitchMode mode) {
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
    if (mode == SwitchMode::FORCE) {
        GitObject commit;
        check_error(
            git_reference_peel(
                commit.get_address(),
                branch_ref.get(),
                GIT_OBJECT_COMMIT),
            "Failed to peel branch reference in " + path);
        git_checkout_options options;
        git_checkout_options_init(&options, GIT_CHECKOUT_OPTIONS_VERSION);
        options.checkout_strategy = GIT_CHECKOUT_FORCE;
        check_error(
            git_checkout_tree(repo.get(), commit.get(), &options),
            "Failed to checkout branch tree in " + path);
    } else {
        GitIndex index;
        check_error(
            git_repository_index(index.get_address(), repo.get()),
            "Failed to open index in " + path);
        git_oid head{};
        const bool has_files =
            git_index_entrycount(index.get()) > 0 &&
            git_reference_name_to_id(&head, repo.get(), "HEAD") == 0;
        GitDiff diff;
        diff_commits(
            repo.get(),
            path,
            has_files ? &head : nullptr,
            target,
            diff);
        advance_worktree(repo.get(), path, target, diff.get(), DELETED_STATUS);
    }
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
    const std::string &branch,
    int timeout) {
    const GitRepository repo(open_repository(path));
    const auto tip = fetch_tip(repo.get(), path, remote_name, branch, timeout);
    if (!tip) {
        return std::nullopt;
    }
    std::array<char, GIT_OID_HEXSZ + 1> text{};
    return git_oid_tostr(text.data(), text.size(), &*tip);
}

std::vector<std::string>
GitManager::fast_forward(const std::string &path, int timeout) {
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

    const git_oid target =
        require_tip(repo.get(), path, remote_name, branch, timeout);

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
    const std::string &remote_branch,
    int timeout) {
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
    TimeoutContext context(timeout > 0 ? timeout : 0);
    push_opts.callbacks = create_timeout_callbacks(&context);
    push_opts.callbacks.push_update_reference = rejected_push_callback;
    check_error(
        git_remote_push(remote.get(), refspecs.get(), &push_opts),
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

BranchSyncState GitManager::compare_branch_to_remote(
    const std::string &path,
    const std::string &source_branch,
    const std::string &target_remote,
    const std::string &target_branch,
    int timeout) {
    const auto target =
        fetch_branch(path, target_remote, target_branch, timeout);
    if (!target) {
        throw std::runtime_error(
            "Missing remote branch " + target_remote + "/" + target_branch +
            " in " + path);
    }
    return compare_branches(
        path,
        std::string(BRANCH_PREFIX) + source_branch,
        *target);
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
