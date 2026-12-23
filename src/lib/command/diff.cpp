#include "command/diff.hpp"
#include "persistence/config.hpp"
#include "persistence/discovery.hpp"
#include "persistence/duplicates.hpp"
#include "presentation/config_diff.hpp"
#include "util/directory_identity.hpp"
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
    DirectoryIdentities identities;
    require_no_errors(find_duplicates(config.trees, identities));
    const auto trees =
        list_directories_once(config.trees, [&](const Tree &tree) {
            return find_repos_strict(
                tree.path,
                tree.repos,
                options.min_depth,
                options.max_depth);
        });
    std::cout << render_config_diff(
        patch_path(config.path),
        config.text,
        make_config_file(trees),
        stdout_supports_color() ? DiffStyle::COLOR : DiffStyle::PLAIN);
    return 0;
}
