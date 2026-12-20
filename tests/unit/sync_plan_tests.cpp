#include "command/sync_plan.hpp"
#include "persistence/config.hpp"
#include "test_utils.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {
SyncObservation declare(const std::string &scenario) {
    auto trees = get_dependencies(
        std::string(TEST_RESOURCES_DIR) + "/scenarios/sync/" + scenario);
    for (auto &tree : trees) {
        tree.path = "/disk/" + tree.root;
    }
    return {
        .trees = trees,
        .resolved_paths = {},
        .repos_on_disk = {},
        .held = {},
        .found = {},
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
                {branch("main", "origin", true)}),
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

TEST(SyncPlanTests, ReposAreRelatedByResolvedPathAcrossTrees) {
    auto observation = declare("crossed_trees.yml");
    observation.resolved_paths = {{"/disk/alias/app", "/disk/work/app"}};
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
