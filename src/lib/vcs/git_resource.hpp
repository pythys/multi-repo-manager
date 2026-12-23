#ifndef SRC_LIB_VCS_GIT_RESOURCE_HPP_
#define SRC_LIB_VCS_GIT_RESOURCE_HPP_

#include <git2.h>
#include <string>
#include <utility>
#include <vector>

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
    GitResource(const GitResource &) = delete;
    GitResource &operator=(const GitResource &) = delete;
};

using GitObject = GitResource<git_object, git_object_free>;
using GitReference = GitResource<git_reference, git_reference_free>;
using GitRemote = GitResource<git_remote, git_remote_free>;
using GitRepository = GitResource<git_repository, git_repository_free>;
using GitCommit = GitResource<git_commit, git_commit_free>;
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
using GitPatch = GitResource<git_patch, git_patch_free>;
using GitDiffStats = GitResource<git_diff_stats, git_diff_stats_free>;

class GitBuffer {
    git_buf buf_;

  public:
    GitBuffer() : buf_(GIT_BUF_INIT_CONST(NULL, 0)) {}
    ~GitBuffer() {
        git_buf_dispose(&buf_);
    }
    GitBuffer(const GitBuffer &) = delete;
    GitBuffer &operator=(const GitBuffer &) = delete;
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

void check_error(int error_code, const std::string &message);

git_repository *open_repository(const std::string &path);

#endif // SRC_LIB_VCS_GIT_RESOURCE_HPP_
