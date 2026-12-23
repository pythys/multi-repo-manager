#include "command/find.hpp"
#include "core/tree.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "persistence/duplicates.hpp"
#include "util/common.hpp"
#include "util/directory_identity.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {
namespace fs = std::filesystem;

struct ReplacedConfig {
    std::vector<Tree> trees;
    std::string error;
};

ReplacedConfig read_config_to_replace(const std::string &save_path) {
    std::error_code ec;
    if (!fs::is_regular_file(save_path, ec) || fs::is_empty(save_path)) {
        return {};
    }
    try {
        return {
            .trees = get_config(fs::absolute(save_path).string()),
            .error = {},
        };
    } catch (const InvalidConfig &e) {
        return {.trees = {}, .error = e.what()};
    }
}

std::vector<Repo> list_relative_to(
    const std::string &root,
    const std::vector<Tree> &declared,
    DirectoryIdentities &identities) {
    const fs::path base = identities.identify_or_spell(root);
    std::vector<Repo> repos;
    for (const auto &tree : declared) {
        for (const auto &repo : tree.repos) {
            const fs::path path = identities.identify_or_spell(
                construct_repo_path(tree.path, repo.name));
            repos.push_back({
                .name = path.lexically_relative(base).string(),
                .remotes = {},
                .branches = {},
            });
        }
    }
    return repos;
}

} // namespace

int run_find(
    const std::vector<std::string> &find_paths,
    const std::string &save_path,
    int min_depth,
    int max_depth) {
    std::vector<std::string> roots = find_paths;
    if (roots.empty()) {
        roots.emplace_back(".");
    }

    std::vector<Tree> trees;
    for (const auto &path : roots) {
        const std::string root = normalize_path(path);
        trees.push_back(Tree{.root = root, .repos = {}, .path = root});
    }
    const ReplacedConfig replaced = read_config_to_replace(save_path);
    const auto require_nothing_lost = [&](const fs::path &unlisted) {
        if (!replaced.error.empty()) {
            throw std::runtime_error(
                "Cannot save to " + save_path +
                ": it may declare a repository in " + unlisted.string() +
                ", which cannot be listed. " + replaced.error);
        }
    };
    DirectoryIdentities identities;
    trees = list_directories_once(trees, [&](const Tree &tree) {
        require_listable(tree.root);
        return find_repos_strict(
            tree.root,
            list_relative_to(tree.root, replaced.trees, identities),
            min_depth,
            max_depth,
            require_nothing_lost);
    });

    if (!save_path.empty()) {
        for (auto &tree : trees) {
            tree.root = root_relative_to(save_path, tree.root);
        }
        write_file(save_path, make_config_file(trees));
        std::cout << "Config saved to " << save_path << "\n";
    } else {
        std::cout << make_config(trees) << "\n";
    }
    return 0;
}
