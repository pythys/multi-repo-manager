#include "vcs/git_resource.hpp"
#include <git2.h>
#include <stdexcept>
#include <string>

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
