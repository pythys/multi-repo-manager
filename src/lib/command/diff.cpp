#include "command/diff.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "presentation/config_diff.hpp"
#include "util/runtime.hpp"
#include <filesystem>
#include <iostream>
#include <string>

namespace {
std::string patch_path(const std::string &config_path) {
    namespace fs = std::filesystem;
    const fs::path path = fs::absolute(config_path).lexically_normal();
    const fs::path relative = path.lexically_relative(fs::current_path());
    const bool inside = !relative.empty() && *relative.begin() != "..";
    return (inside ? relative : path.filename()).generic_string();
}
} // namespace

int run_diff(const DiffOptions &options) {
    const ConfigDocument config = load_config_strict(options.config_file);
    std::vector<Tree> trees = config.trees;
    for (auto &tree : trees) {
        tree.repos = find_repos_strict(
            normalize_path(tree.root),
            tree.repos,
            options.min_depth,
            options.max_depth);
    }
    std::cout << render_config_diff(
        patch_path(config.path),
        config.text,
        make_config_file(trees),
        stdout_supports_color() ? DiffStyle::COLOR : DiffStyle::PLAIN);
    return 0;
}
