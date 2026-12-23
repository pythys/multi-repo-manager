#include "core/run_state.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

std::vector<TreeRun> queue_runs(const std::vector<Tree> &trees) {
    std::vector<TreeRun> runs;
    runs.reserve(trees.size());
    for (const auto &tree : trees) {
        runs.push_back({.root = tree.root, .repos = {}});
        for (const auto &repo : tree.repos) {
            runs.back().repos.push_back({
                .name = repo.name,
                .phase = RepoPhase::QUEUED,
                .messages = {},
            });
        }
    }
    return runs;
}

void apply_event(std::vector<TreeRun> &runs, TrackerEvent event) {
    for (auto &tree : runs) {
        if (tree.root != event.root) {
            continue;
        }
        const auto run =
            std::ranges::find(tree.repos, event.repo, &RepoRun::name);
        if (run == tree.repos.end()) {
            continue;
        }
        if (event.removed) {
            tree.repos.erase(run);
            return;
        }
        run->phase = event.phase;
        if (!event.message.empty()) {
            run->messages.push_back(
                {.text = std::move(event.message), .level = event.level});
        }
        return;
    }
    throw std::runtime_error("Repo not found");
}
