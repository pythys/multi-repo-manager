#include "core/nesting.hpp"
#include <filesystem>

std::optional<std::string>
find_enclosing(const std::set<std::string> &repos, const std::string &repo) {
    std::filesystem::path directory = repo;
    while (directory.has_relative_path()) {
        directory = directory.parent_path();
        const auto enclosing = repos.find(directory.string());
        if (!directory.empty() && enclosing != repos.end()) {
            return *enclosing;
        }
    }
    const auto root = repos.find(".");
    return repo == "." || root == repos.end() ? std::nullopt
                                              : std::optional(*root);
}

int repo_depth(const std::set<std::string> &repos, const std::string &repo) {
    if (repo == ".") {
        return 0;
    }
    const auto enclosing = find_enclosing(repos, repo);
    return enclosing ? repo_depth(repos, *enclosing) + 1 : 1;
}
