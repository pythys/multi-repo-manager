#ifndef SRC_LIB_PERSISTENCE_DISCOVERY_HPP_
#define SRC_LIB_PERSISTENCE_DISCOVERY_HPP_

#include "core/tree.hpp"
#include "util/constants.hpp"
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

std::string normalize_path(const std::string &path);

void require_listable(const std::string &path);

std::vector<Repo> find_repos(
    const std::string &path,
    int min_depth = 0,
    int max_depth = UNLIMITED_DEPTH);

std::vector<Repo> find_repos_strict(
    const std::string &path,
    const std::vector<Repo> &declared,
    int min_depth,
    int max_depth,
    const std::function<void(const std::filesystem::path &)> &on_unlisted = {});

#endif // SRC_LIB_PERSISTENCE_DISCOVERY_HPP_
