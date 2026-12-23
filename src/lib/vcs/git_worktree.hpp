#ifndef SRC_LIB_VCS_GIT_WORKTREE_HPP_
#define SRC_LIB_VCS_GIT_WORKTREE_HPP_

#include "vcs/git_resource.hpp"
#include <git2.h>
#include <string>
#include <vector>

void diff_commits(
    git_repository *repo,
    const std::string &path,
    const git_oid *from,
    const git_oid &to,
    GitDiff &diff);

std::vector<std::string> summarize_advance(
    const std::string &path,
    const git_oid &from,
    const git_oid &to,
    git_diff *diff);

void advance_worktree(
    git_repository *repo,
    const std::string &path,
    const git_oid &to,
    git_diff *diff,
    unsigned int harmless_status = 0);

#endif // SRC_LIB_VCS_GIT_WORKTREE_HPP_
