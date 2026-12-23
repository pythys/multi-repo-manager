#include "test_utils.hpp"
#include "vcs/git_resource.hpp"
#include <filesystem>
#include <git2.h>
#include <string>
#include <vector>

namespace test_utils {

void commit(const std::string &path, const std::string &message) {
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

    GitResource<git_signature, git_signature_free> signature;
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

void create_branch(const std::string &path, const std::string &branch_name) {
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

void stage(const fs::path &repo, const std::string &file) {
    const std::string path = repo.string();
    const GitRepository opened(open_repository(path));
    GitIndex index;
    check_error(
        git_repository_index(index.get_address(), opened.get()),
        "Failed to open index in " + path);
    const bool deleted = !fs::exists(fs::symlink_status(repo / file));
    check_error(
        deleted ? git_index_remove_bypath(index.get(), file.c_str())
                : git_index_add_bypath(index.get(), file.c_str()),
        "Failed to stage " + file + " in " + path);
    check_error(
        git_index_write(index.get()),
        "Failed to write index in " + path);
}

} // namespace test_utils
