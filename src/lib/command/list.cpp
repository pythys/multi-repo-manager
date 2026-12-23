#include "command/list.hpp"
#include "core/tree.hpp"
#include "persistence/config.hpp"
#include "persistence/duplicates.hpp"
#include "presentation/report.hpp"
#include "util/runtime.hpp"
#include <algorithm>
#include <iostream>
#include <vector>

namespace {
bool all_repos_empty(const std::vector<Tree> &trees) {
    return std::ranges::all_of(trees, [](const Tree &t) {
        return t.repos.empty();
    });
}
} // namespace

int run_list(const ListOptions &options) {
    const auto [config, duplicates] = select_repos(options.selector);
    require_no_errors(duplicates);

    if (config.empty() || all_repos_empty(config)) {
        if (options.summary_mode) {
            std::cout << "No trees found.\n";
        } else {
            std::cout << "No repositories found.\n";
        }
        return 0;
    }

    print_list_report(
        config,
        options.summary_mode ? ListFormat::SUMMARY : ListFormat::TABLE,
        detect_output_mode(),
        options.quiet ? OutputStyle::QUIET : OutputStyle::FULL);

    return 0;
}
