#ifndef SRC_LIB_PERSISTENCE_DUPLICATES_HPP_
#define SRC_LIB_PERSISTENCE_DUPLICATES_HPP_

#include "core/tree.hpp"
#include "util/directory_identity.hpp"
#include <compare>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct RepoKey {
    std::string root;
    std::string name;

    auto operator<=>(const RepoKey &) const = default;
};

using RepoErrors = std::map<RepoKey, std::string>;

RepoErrors find_duplicates(
    const std::vector<Tree> &trees,
    DirectoryIdentities &identities);

RepoErrors
keep_errors_of(const RepoErrors &errors, const std::vector<Tree> &trees);

void require_no_errors(const RepoErrors &errors);

std::vector<Tree> list_directories_once(
    const std::vector<Tree> &trees,
    const std::function<std::vector<Repo>(const Tree &)> &scan);

#endif // SRC_LIB_PERSISTENCE_DUPLICATES_HPP_
