#include "command/sync_plan.hpp"
#include "persistence/config.hpp"
#include "test_utils.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
SyncObservation declare(const std::string &scenario) {
    auto trees = list_parents_first(get_config(
        std::string(TEST_RESOURCES_DIR) + "/scenarios/sync/" + scenario));
    for (auto &tree : trees) {
        tree.path = "/disk/" + tree.root;
    }
    return {
        .trees = trees,
        .resolved_paths = {},
        .repos_on_disk = {},
        .held = {},
        .found = {},
        .duplicates = {},
    };
}

Remote remote(const std::string &name, const std::string &url) {
    return {.name = name, .url = url};
}

Branch
branch(const std::string &name, const std::string &remote, bool is_current) {
    return {.name = name, .remote = remote, .is_current = is_current};
}

RepoState on_disk(
    const std::vector<Remote> &remotes,
    const std::vector<Branch> &branches = {}) {
    return {.remotes = remotes, .branches = branches, .error = ""};
}

SyncOptions prune_all() {
    SyncOptions options;
    options.prune_remotes = true;
    options.prune_branches = true;
    options.prune_repos = true;
    return options;
}

std::string
plan(const SyncObservation &observation, const SyncOptions &options = {}) {
    return render_sync_plan(plan_sync(observation, options));
}

std::vector<std::string> relations(const SyncPlan &plan) {
    std::vector<std::string> lines;
    for (const auto &repo : plan.repos) {
        const std::string label = repo.root + ":" + repo.name;
        if (repo.parent) {
            const RepoPlan &parent = plan.repos.at(*repo.parent);
            lines.push_back(label + " in " + parent.root + ":" + parent.name);
        } else {
            lines.push_back(label);
        }
    }
    return lines;
}
} // namespace

TEST(SyncPlanTests, MissingReposAreCloned) {
    EXPECT_EQ(
        "work/app\n"
        "  clone new-url\n"
        "  add remote `upstream` (upstream-url)\n"
        "  create branch `master` tracking `origin/master`\n"
        "  create branch `dev` tracking `upstream/dev`\n"
        "  create branch `topic` tracking `origin/topic`\n"
        "  switch to branch `master`\n"
        "work/app/lib\n"
        "  clone lib-url\n",
        plan(declare("plan.yml")));
}

TEST(SyncPlanTests, ReposOnDiskAreReconciled) {
    auto observation = declare("plan.yml");
    observation.repos_on_disk = {
        {
            "/disk/work/app",
            on_disk(
                {remote("extra", "extra-url"), remote("origin", "old-url")},
                {
                    branch("dev", "", true),
                    branch("local", "", false),
                    branch("master", "origin", false),
                    branch("stale", "origin", false),
                }),
        },
        {"/disk/work/app/lib", on_disk({remote("origin", "lib-url")})},
    };
    const std::string changes =
        "  change remote `origin` to new-url\n"
        "  add remote `upstream` (upstream-url)\n"
        "  change branch `dev` to track `upstream/dev`\n"
        "  create branch `topic` tracking `origin/topic`\n"
        "  switch to branch `master`\n";

    EXPECT_EQ(
        "work/app\n" + changes + "  keep branch `stale`: not in config\n",
        plan(observation));
    EXPECT_EQ(
        "work/app\n"
        "  remove remote `extra`\n" +
            changes + "  remove branch `stale`\n",
        plan(observation, prune_all()));
}

TEST(SyncPlanTests, NothingChangesWhenTheDiskMatchesTheConfig) {
    auto observation = declare("plan.yml");
    observation.repos_on_disk = {
        {
            "/disk/work/app",
            on_disk(
                {
                    remote("origin", "new-url"),
                    remote("upstream", "upstream-url"),
                },
                {
                    branch("dev", "upstream", false),
                    branch("master", "origin", true),
                    branch("topic", "origin", false),
                }),
        },
        {
            "/disk/work/app/lib",
            on_disk(
                {remote("origin", "lib-url")},
                {branch("master", "origin", true)}),
        },
    };
    EXPECT_EQ("Nothing would change\n", plan(observation));
    EXPECT_EQ("", render_sync_plan(plan_sync(observation, {}), true));
}

TEST(SyncPlanTests, ReposThatCannotBeSyncedAreErrors) {
    auto observation = declare("plan_errors.yml");
    const SyncPlan broken = plan_sync(observation, {});
    EXPECT_TRUE(has_errors(broken));
    EXPECT_EQ(
        "work/app\n"
        "  error: No remote `origin` to clone from\n"
        "work/app/lib\n"
        "  error: Skipped: parent `app` could not be cloned\n"
        "work/app/lib/leaf\n"
        "  error: Skipped: parent `app/lib` could not be cloned\n"
        "work/tool\n"
        "  error: Branch `dev` needs remote `fork`, which is not in config\n"
        "  error: Branch `topic` has no remote\n"
        "Nothing would change\n",
        render_sync_plan(broken));

    observation.repos_on_disk = {
        {"/disk/work/app/lib", on_disk({remote("origin", "lib-url")})},
        {
            "/disk/work/tool",
            on_disk(
                {remote("fork", "fork-url"), remote("origin", "tool-url")},
                {branch("dev", "fork", true)}),
        },
    };
    const std::string parent_error =
        "work/app\n"
        "  error: No remote `origin` to clone from\n"
        "work/app/lib/leaf\n"
        "  clone leaf-url\n"
        "work/tool\n";
    const std::string topic_error = "  error: Branch `topic` has no remote\n";
    EXPECT_EQ(parent_error + topic_error, plan(observation));
    EXPECT_EQ(
        parent_error +
            "  error: Branch `dev` needs remote `fork`, which is not in "
            "config\n" +
            topic_error,
        plan(observation, prune_all()));

    observation = declare("plan.yml");
    observation.repos_on_disk = {
        {"/disk/work/app", {.remotes = {}, .branches = {}, .error = "broken"}},
        {"/disk/work/app/lib", on_disk({remote("origin", "lib-url")})},
    };
    EXPECT_EQ(
        "work/app\n"
        "  error: broken\n"
        "Nothing would change\n",
        plan(observation));
}

TEST(SyncPlanTests, RemotesWithoutAUrlAreOnlyKeptAsTheyAre) {
    auto observation = declare("plan_empty_urls.yml");
    const std::string tool_error =
        "work/tool\n"
        "  error: Remote `fork` has no URL in config\n";
    EXPECT_EQ(
        "work/app\n"
        "  error: Remote `origin` has no URL to clone from\n" +
            tool_error + "Nothing would change\n",
        plan(observation));

    observation.repos_on_disk = {
        {"/disk/work/app", on_disk({remote("origin", "")})},
        {"/disk/work/tool", on_disk({remote("origin", "tool-url")})},
    };
    EXPECT_EQ(tool_error + "Nothing would change\n", plan(observation));

    auto &tool = observation.repos_on_disk.at("/disk/work/tool");
    tool.remotes = {remote("fork", "fork-url"), remote("origin", "tool-url")};
    EXPECT_EQ(tool_error + "Nothing would change\n", plan(observation));

    tool.remotes = {remote("fork", ""), remote("origin", "old-url")};
    EXPECT_EQ(
        "work/tool\n"
        "  change remote `origin` to tool-url\n",
        plan(observation));
}

TEST(SyncPlanTests, ReposAreRelatedByResolvedPathAcrossTrees) {
    auto observation = declare("crossed_trees.yml");
    observation.resolved_paths = {{"/disk/alias/app", "/disk/work/app"}};
    observation.duplicates = {
        {{.root = "alias", .name = "app"}, "Already declared as `work/app`"},
    };
    const std::string duplicate = "alias/app\n"
                                  "  error: Already declared as `work/app`\n";
    EXPECT_EQ(
        "work/app/plugins/auth\n"
        "  clone origin\n"
        "work/app\n"
        "  clone origin\n" +
            duplicate,
        plan(observation));

    observation.trees.at(1).repos.at(0).remotes.clear();
    EXPECT_EQ(
        "work/app/plugins/auth\n"
        "  error: Skipped: parent `app` could not be cloned\n"
        "work/app\n"
        "  error: No remote `origin` to clone from\n" +
            duplicate + "Nothing would change\n",
        plan(observation));
}

TEST(SyncPlanTests, ReposFollowTheClosestRepoThatEnclosesThem) {
    auto observation = declare("nested_out_of_order.yml");
    observation.resolved_paths = {{"/disk/work/.", "/disk/work"}};
    const std::vector<std::string> in_work = {
        "work:.",
        "work:lib in work:.",
        "work:app in work:.",
        "work:app/plugins/auth in work:app",
        "work:app/plugins/auth/vendor/deep in work:app/plugins/auth",
        "work:app-old in work:.",
        "work:app-old/lib in work:app-old",
        "work/lib/vendor:json in work:lib",
        "work/lib/vendor:json/parser in work/lib/vendor:json",
    };
    auto apart = in_work;
    apart.insert(
        apart.end(),
        {
            "other:deep/down/repo",
            "other:tool",
            "other:tool/addon in other:tool",
        });
    EXPECT_EQ(apart, relations(plan_sync(observation, {})));

    observation.resolved_paths = {
        {"/disk/work/.", "/disk/work"},
        {"/disk/other/deep/down/repo", "/disk/work/app/down/repo"},
        {"/disk/other/tool", "/disk/work/lib/vendor/json/tool"},
        {"/disk/other/tool/addon", "/disk/work/lib/vendor/json/tool/addon"},
    };
    auto linked = in_work;
    linked.insert(
        linked.end(),
        {
            "other:deep/down/repo in work:app",
            "other:tool in work/lib/vendor:json",
            "other:tool/addon in other:tool",
        });
    EXPECT_EQ(linked, relations(plan_sync(observation, {})));
}

TEST(SyncPlanTests, ARepoAtTheFilesystemRootEnclosesEveryOther) {
    auto observation = declare("crossed_trees.yml");
    observation.resolved_paths = {{"/disk/alias/app", "/"}};
    EXPECT_EQ(
        (std::vector<std::string>{
            "work/app/plugins:auth in work:app",
            "work:app in alias:app",
            "alias:app",
        }),
        relations(plan_sync(observation, {})));
}

TEST(SyncPlanTests, ChildrenWaitForADuplicateDeclaredFirstOutOfScope) {
    auto observation = declare("plan.yml");
    observation.duplicates = {
        {{.root = "work", .name = "app"}, "Already declared as `main/app`"},
    };
    EXPECT_EQ(
        "work/app\n"
        "  error: Already declared as `main/app`\n"
        "work/app/lib\n"
        "  error: Skipped: parent `app` could not be cloned\n"
        "Nothing would change\n",
        plan(observation));
}

TEST(SyncPlanTests, PruneKeepsWhateverADeclaredRepoIsReachedThrough) {
    SyncObservation observation;
    observation.held = {
        {
            .label = "work/app/auth",
            .path = "/real/auth",
            .depends_on = {"/disk/work/app/plugins", "/disk/work/app"},
        },
        {
            .label = "fork/deep/lib",
            .path = "/disk/fork/deep/lib",
            .depends_on = {},
        },
    };
    observation.found = {
        {.label = "work/app", .path = "/disk/work/app"},
        {.label = "work/app-old", .path = "/disk/work/app-old"},
        {.label = "fork/deep", .path = "/disk/fork/deep"},
        {.label = "fork/deep/lib", .path = "/disk/fork/deep/lib"},
        {.label = "fork/deep/lib/junk", .path = "/disk/fork/deep/lib/junk"},
        {.label = "deep/lib/junk", .path = "/disk/fork/deep/lib/junk"},
        {.label = "alias", .path = "/real/auth"},
    };
    EXPECT_EQ(
        "delete repo `work/app-old`\n"
        "delete repo `fork/deep/lib/junk`\n"
        "keep repo `work/app`: contains `work/app/auth`\n"
        "keep repo `fork/deep`: contains `fork/deep/lib`\n",
        plan(observation, prune_all()));
}

TEST(SyncPlanTests, PruneKeepsWhateverHoldsAnotherPathToADeclaredRepo) {
    SyncObservation observation;
    observation.held = {
        {.label = "work/app", .path = "/mount/app", .depends_on = {}},
    };
    observation.found = {
        {.label = "outer", .path = "/disk/outer", .inside = {"/disk/outer"}},
        {
            .label = "outer/app",
            .path = "/mount/app",
            .inside = {"/mount/app", "/disk/outer"},
        },
        {
            .label = "outer/junk",
            .path = "/disk/outer/junk",
            .inside = {"/disk/outer/junk", "/disk/outer"},
        },
    };
    EXPECT_EQ(
        "delete repo `outer/junk`\n"
        "keep repo `outer`: contains `work/app`\n",
        plan(observation, prune_all()));
}

TEST(SyncPlanTests, PruneDeletesNothingWhenADeclaredRepoCannotBeRead) {
    SyncObservation observation;
    observation.held = {
        {
            .label = "work/app",
            .path = "/disk/work/app",
            .depends_on = {},
            .error = "broken",
        },
        {.label = "work/lib", .path = "/disk/work/lib", .depends_on = {}},
    };
    observation.found = {{.label = "work/junk", .path = "/disk/work/junk"}};
    const SyncPlan refused = plan_sync(observation, prune_all());
    EXPECT_TRUE(refused.pruned.empty());
    EXPECT_TRUE(has_errors(refused));
    EXPECT_EQ(
        "error: Deleting no repo: cannot read declared repo `work/app`: "
        "broken\n"
        "Nothing would change\n",
        render_sync_plan(refused));
}
