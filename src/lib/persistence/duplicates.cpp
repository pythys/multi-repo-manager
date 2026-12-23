#include "persistence/duplicates.hpp"
#include "util/common.hpp"
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

namespace {
namespace fs = std::filesystem;

struct Place {
    std::ptrdiff_t distance;
    std::size_t tree;
    std::string name;

    auto operator<=>(const Place &) const = default;
};

std::ptrdiff_t distance_from_root(const Repo &repo) {
    const fs::path name(repo.name);
    return name == "." ? 0 : std::distance(name.begin(), name.end());
}

std::vector<Tree>
merge_same_roots(const std::vector<Tree> &trees, DirectoryIdentities &same) {
    std::vector<Tree> merged;
    std::map<std::string, std::size_t> indexes;
    for (const auto &tree : trees) {
        const auto [known, inserted] =
            indexes.emplace(same.identify_or_spell(tree.path), merged.size());
        if (inserted) {
            merged.push_back(tree);
        } else {
            auto &repos = merged.at(known->second).repos;
            repos.insert(repos.end(), tree.repos.begin(), tree.repos.end());
        }
    }
    return merged;
}
} // namespace

RepoErrors find_duplicates(
    const std::vector<Tree> &trees,
    DirectoryIdentities &identities) {
    RepoErrors duplicates;
    std::map<std::string, std::string> declared;
    for (const auto &tree : trees) {
        for (const auto &repo : tree.repos) {
            const auto [first, inserted] = declared.emplace(
                identities.identify_or_spell(
                    construct_repo_path(tree.path, repo.name)),
                construct_repo_path(tree.root, repo.name));
            if (!inserted) {
                duplicates.emplace(
                    RepoKey{.root = tree.root, .name = repo.name},
                    "Already declared as `" + first->second + "`");
            }
        }
    }
    return duplicates;
}

RepoErrors
keep_errors_of(const RepoErrors &errors, const std::vector<Tree> &trees) {
    RepoErrors kept;
    for (const auto &tree : trees) {
        for (const auto &repo : tree.repos) {
            const auto error =
                errors.find({.root = tree.root, .name = repo.name});
            if (error != errors.end()) {
                kept.insert(*error);
            }
        }
    }
    return kept;
}

void require_no_errors(const RepoErrors &errors) {
    std::vector<std::string> lines;
    lines.reserve(errors.size());
    for (const auto &[repo, error] : errors) {
        lines.push_back(
            construct_repo_path(repo.root, repo.name) + ": " + error);
    }
    if (!lines.empty()) {
        throw std::runtime_error(join(lines, "\n"));
    }
}

std::vector<Tree> list_directories_once(
    const std::vector<Tree> &trees,
    const std::function<std::vector<Repo>(const Tree &)> &scan) {
    DirectoryIdentities identities;
    std::vector<Tree> found = merge_same_roots(trees, identities);
    std::map<std::string, Place> nearest;
    for (std::size_t i = 0; i < found.size(); ++i) {
        Tree &tree = found[i];
        tree.repos = scan(tree);
        for (const auto &repo : tree.repos) {
            const Place place{
                .distance = distance_from_root(repo),
                .tree = i,
                .name = repo.name,
            };
            const auto known = nearest.emplace(
                identities.identify_or_spell(
                    construct_repo_path(tree.path, repo.name)),
                place);
            known.first->second = std::min(known.first->second, place);
        }
    }

    std::set<std::pair<std::size_t, std::string>> listed;
    for (const auto &[_, place] : nearest) {
        listed.emplace(place.tree, place.name);
    }
    for (std::size_t i = 0; i < found.size(); ++i) {
        std::erase_if(found[i].repos, [&](const Repo &repo) {
            return !listed.contains({i, repo.name});
        });
    }
    return found;
}
