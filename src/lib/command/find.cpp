#include "command/find.hpp"
#include "core/tree.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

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
        const std::string normalized_root = normalize_path(path);
        trees.push_back(
            Tree{
                .root = normalized_root,
                .repos = find_repos(normalized_root, min_depth, max_depth),
            });
    }

    if (!save_path.empty()) {
        std::ofstream file(save_path);
        file << make_config_file(trees);
        file.close();
        std::cout << "Config saved to " << save_path << "\n";
    } else {
        std::cout << make_config(trees) << "\n";
    }
    return 0;
}
