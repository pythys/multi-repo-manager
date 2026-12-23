#include "command/find.hpp"
#include "persistence/config.hpp"
#include "test_utils.hpp"
#include "util/common.hpp"
#include "vcs/git_guard.hpp"
#include "vcs/git_manager.hpp"
#include <filesystem>
#include <gtest/gtest.h>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

std::string config_scenario(const std::string &filename) {
    return std::string(TEST_RESOURCES_DIR) + "/scenarios/config/" + filename;
}

std::vector<Tree> parse_config(const std::string &filename) {
    return get_config(config_scenario(filename));
}

namespace {
const GitGuard git_guard;
using test_utils::contains;
using test_utils::file_url;
using test_utils::TempDir;

std::vector<Tree> selected_trees(const RepositorySelector &selector) {
    return select_repos(selector).trees;
}

std::vector<Tree>
trees_between(const std::string &config, int min_depth, int max_depth) {
    RepositorySelector selector;
    selector.config_file = config;
    selector.min_depth = min_depth;
    selector.max_depth = max_depth;
    return selected_trees(selector);
}

std::string config_error(const std::string &config) {
    try {
        get_config(config);
    } catch (const std::exception &e) {
        return e.what();
    }
    return "";
}

Repo make_test_repo(const std::string &name) {
    return Repo{
        .name = name,

        .remotes = {},
        .branches = {},
    };
}

Tree make_test_tree(const std::string &root, std::vector<Repo> repos) {
    return Tree{.root = root, .repos = std::move(repos)};
}
} // namespace

TEST(ConfigTests, WithoutNesting) {
    std::vector<Tree> trees = parse_config("nested_repositories.yml");
    EXPECT_EQ(trees[0].repos.size(), 4);
}

TEST(ConfigTests, MultipleTrees) {
    std::vector<Tree> trees = parse_config("multiple_trees.yml");
    EXPECT_EQ(trees.size(), 2);
}

TEST(ConfigTests, FilterTreesByExactRoot) {
    const std::vector<Tree> trees = {
        Tree{.root = "r/client", .repos = {}},
        Tree{.root = "r/fork", .repos = {}},
        Tree{.root = "r/personal", .repos = {}},
    };
    const std::vector<Tree> filtered = filter_trees_by_root(trees, {"r/fork"});
    ASSERT_EQ(1, filtered.size());
    EXPECT_EQ("r/fork", filtered[0].root);
}

TEST(ConfigTests, FilterTreesByPattern) {
    const std::vector<Tree> trees = {
        Tree{.root = "r/client", .repos = {}},
        Tree{.root = "r/fork", .repos = {}},
        Tree{.root = "r/personal", .repos = {}},
    };
    const std::vector<Tree> filtered =
        filter_trees_by_root(trees, {"r/*", "*personal"});
    ASSERT_EQ(3, filtered.size());
}

TEST(ConfigTests, FilterTreesByNameExactMatch) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {
                make_test_repo("frontend"),
                make_test_repo("backend"),
                make_test_repo("database"),
            }),
    };
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {"backend"});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(1, filtered[0].repos.size());
    EXPECT_EQ("backend", filtered[0].repos[0].name);
}

TEST(ConfigTests, FilterTreesByNameWildcardPattern) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {
                make_test_repo("api-gateway"),
                make_test_repo("api-service"),
                make_test_repo("frontend-app"),
            }),
    };
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {"*api*"});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(2, filtered[0].repos.size());
    EXPECT_EQ("api-gateway", filtered[0].repos[0].name);
    EXPECT_EQ("api-service", filtered[0].repos[1].name);
}

TEST(ConfigTests, FilterTreesByNameMultiplePatterns) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {
                make_test_repo("frontend"),
                make_test_repo("backend"),
                make_test_repo("mobile"),
            }),
    };
    const std::vector<Tree> filtered =
        filter_trees_by_name(trees, {"frontend", "mobile"});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(2, filtered[0].repos.size());
    EXPECT_EQ("frontend", filtered[0].repos[0].name);
    EXPECT_EQ("mobile", filtered[0].repos[1].name);
}

TEST(ConfigTests, FilterTreesByNamePrunesEmptyTrees) {
    const std::vector<Tree> trees = {
        make_test_tree("projects1", {make_test_repo("frontend")}),
        make_test_tree("projects2", {make_test_repo("backend")}),
    };
    const std::vector<Tree> filtered =
        filter_trees_by_name(trees, {"frontend"});
    ASSERT_EQ(1, filtered.size());
    EXPECT_EQ("projects1", filtered[0].root);
}

TEST(ConfigTests, FilterTreesByNameNoMatch) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {make_test_repo("frontend"), make_test_repo("backend")}),
    };
    const std::vector<Tree> filtered =
        filter_trees_by_name(trees, {"nonexistent"});
    EXPECT_EQ(0, filtered.size());
}

TEST(ConfigTests, FilterTreesByNameEmptyPatterns) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {make_test_repo("frontend"), make_test_repo("backend")}),
    };
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(2, filtered[0].repos.size());
}

TEST(ConfigTests, FilterTreesByNameQuestionMarkWildcard) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {
                make_test_repo("app1"),
                make_test_repo("app2"),
                make_test_repo("app12"),
            }),
    };
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {"app?"});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(2, filtered[0].repos.size());
    EXPECT_EQ("app1", filtered[0].repos[0].name);
    EXPECT_EQ("app2", filtered[0].repos[1].name);
}

TEST(ConfigTests, FilterTreesByNameCaseSensitive) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "projects",
            {make_test_repo("Frontend"), make_test_repo("frontend")}),
    };
    const std::vector<Tree> filtered =
        filter_trees_by_name(trees, {"frontend"});
    ASSERT_EQ(1, filtered.size());
    ASSERT_EQ(1, filtered[0].repos.size());
    EXPECT_EQ("frontend", filtered[0].repos[0].name);
}

TEST(ConfigTests, CombinedFilterRootThenName) {
    const std::vector<Tree> trees = {
        make_test_tree(
            "work/client",
            {make_test_repo("api"), make_test_repo("frontend")}),
        make_test_tree(
            "work/internal",
            {make_test_repo("api"), make_test_repo("backend")}),
        make_test_tree("personal/hobby", {make_test_repo("api")}),
    };
    auto filtered = filter_trees_by_root(trees, {"work/*"});
    filtered = filter_trees_by_name(filtered, {"api"});
    ASSERT_EQ(2, filtered.size());
    EXPECT_EQ("work/client", filtered[0].root);
    EXPECT_EQ("work/internal", filtered[1].root);
    ASSERT_EQ(1, filtered[0].repos.size());
    ASSERT_EQ(1, filtered[1].repos.size());
    EXPECT_EQ("api", filtered[0].repos[0].name);
    EXPECT_EQ("api", filtered[1].repos[0].name);
}

TEST(ConfigTests, CombinedFilterPrunesAllTrees) {
    const std::vector<Tree> trees = {
        make_test_tree("work/client", {make_test_repo("frontend")}),
        make_test_tree("work/internal", {make_test_repo("backend")}),
    };
    auto filtered = filter_trees_by_root(trees, {"work/*"});
    filtered = filter_trees_by_name(filtered, {"nonexistent"});
    EXPECT_EQ(0, filtered.size());
}

TEST(ConfigTests, CombinedFilterNameBeforeRootPruning) {
    const std::vector<Tree> trees = {
        make_test_tree("work/client", {make_test_repo("api")}),
        make_test_tree("personal/hobby", {make_test_repo("backend")}),
    };
    auto filtered = filter_trees_by_root(trees, {"work/*"});
    filtered = filter_trees_by_name(filtered, {"backend"});
    EXPECT_EQ(0, filtered.size());
}

TEST(ConfigTests, FilterTreesByNameEmptyTreesList) {
    const std::vector<Tree> trees = {};
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {"pattern"});
    EXPECT_EQ(0, filtered.size());
}

TEST(ConfigTests, FilterTreesByNameTreeWithNoRepos) {
    const std::vector<Tree> trees = {
        make_test_tree("empty-tree", {}),
        make_test_tree("projects", {make_test_repo("api")}),
    };
    const std::vector<Tree> filtered = filter_trees_by_name(trees, {"api"});
    ASSERT_EQ(1, filtered.size());
    EXPECT_EQ("projects", filtered[0].root);
    ASSERT_EQ(1, filtered[0].repos.size());
}

TEST(ConfigTests, SelectReposFromConfigFile) {
    const auto trees = selected_trees({
        .config_file = config_scenario("nested_repositories.yml"),
        .find_paths = {},
        .root_patterns = {},
        .name_patterns = {},
    });
    ASSERT_EQ(1, trees.size());
    EXPECT_EQ("nested", trees[0].root);
    EXPECT_EQ(4, trees[0].repos.size());
}

TEST(ConfigTests, SelectReposFromConfigHonorsDepthRange) {
    const std::string config = config_scenario("nested_repositories.yml");

    const auto shallow = trees_between(config, 0, 1);
    ASSERT_EQ(1, shallow.size());
    ASSERT_EQ(1, shallow[0].repos.size());
    EXPECT_EQ("parent", shallow[0].repos[0].name);

    const auto middle = trees_between(config, 2, 2);
    ASSERT_EQ(1, middle.size());
    ASSERT_EQ(2, middle[0].repos.size());
    EXPECT_EQ("parent/child1", middle[0].repos[0].name);
    EXPECT_EQ("parent/child2", middle[0].repos[1].name);

    const auto deep = trees_between(config, 3, 3);
    ASSERT_EQ(1, deep.size());
    ASSERT_EQ(1, deep[0].repos.size());
    EXPECT_EQ("parent/child1/not_a_repo/grandchild1", deep[0].repos[0].name);

    EXPECT_TRUE(trees_between(config, 0, 0).empty());
}

TEST(ConfigTests, SelectReposFromConfigHonorsRootRepoDepth) {
    const std::string config = config_scenario("depth_ranges.yml");

    const auto root_only = trees_between(config, 0, 0);
    ASSERT_EQ(1, root_only.size());
    ASSERT_EQ(1, root_only[0].repos.size());
    EXPECT_EQ(".", root_only[0].repos[0].name);

    const auto top = trees_between(config, 0, 1);
    ASSERT_EQ(1, top.size());
    ASSERT_EQ(3, top[0].repos.size());
    EXPECT_EQ(".", top[0].repos[0].name);
    EXPECT_EQ("app", top[0].repos[1].name);
    EXPECT_EQ("vendor/widgets", top[0].repos[2].name);

    const auto second = trees_between(config, 2, 2);
    ASSERT_EQ(1, second.size());
    ASSERT_EQ(1, second[0].repos.size());
    EXPECT_EQ("app/plugins/auth", second[0].repos[0].name);

    const auto third = trees_between(config, 3, 3);
    ASSERT_EQ(1, third.size());
    ASSERT_EQ(1, third[0].repos.size());
    EXPECT_EQ("app/plugins/auth/vendor/deep", third[0].repos[0].name);
}

TEST(ConfigTests, DeclaredAndFoundReposHaveTheSameDepth) {
    const std::vector<std::vector<std::string>> levels = {
        {"."},
        {"app", "app-old", "lib"},
        {"app-old/lib", "app/plugins/auth"},
        {"app/plugins/auth/vendor/deep"},
        {},
    };
    const auto names = [](const std::vector<Tree> &trees) {
        std::set<std::string> found;
        for (const auto &repo :
             trees.empty() ? std::vector<Repo>{} : trees.front().repos) {
            found.insert(repo.name);
        }
        return std::vector<std::string>(found.begin(), found.end());
    };
    const std::string config =
        config_scenario("../sync/nested_out_of_order.yml");
    TempDir temp;
    const std::vector<Tree> trees = get_config(config);
    for (const auto &repo : trees.front().repos) {
        test_utils::create_repo((temp.path() / repo.name).string());
    }

    int depth = 0;
    for (const auto &expected : levels) {
        RepositorySelector on_disk;
        on_disk.find_paths = {temp.path().string()};
        on_disk.min_depth = depth;
        on_disk.max_depth = depth;
        EXPECT_EQ(expected, names(selected_trees(on_disk)));

        RepositorySelector declared;
        declared.config_file = config;
        declared.root_patterns = {"work"};
        declared.min_depth = depth;
        declared.max_depth = depth;
        EXPECT_EQ(expected, names(selected_trees(declared)));
        ++depth;
    }
}

TEST(ConfigTests, ConfigDepthAppliesBeforeNameFiltering) {
    RepositorySelector selector;
    selector.config_file = config_scenario("nested_repositories.yml");
    selector.name_patterns = {"*grandchild*"};
    selector.max_depth = 2;
    EXPECT_TRUE(selected_trees(selector).empty());

    selector.min_depth = 3;
    selector.max_depth = 3;
    const auto deep = selected_trees(selector);
    ASSERT_EQ(1, deep.size());
    ASSERT_EQ(1, deep[0].repos.size());
    EXPECT_EQ("parent/child1/not_a_repo/grandchild1", deep[0].repos[0].name);
}

TEST(ConfigTests, RejectsDuplicateRepositories) {
    TempDir temp;
    const std::string config = (temp.path() / "repos.yml").string();
    write_file(
        config,
        make_config_file({
            make_test_tree(
                "projects",
                {make_test_repo("app"), make_test_repo("app")}),
        }));

    EXPECT_THROW(get_config(config), std::runtime_error);
}

TEST(ConfigTests, SelectReposWithRootFilter) {
    const auto trees = selected_trees({
        .config_file = config_scenario("multiple_trees.yml"),
        .find_paths = {},
        .root_patterns = {"first*"},
        .name_patterns = {},
    });
    ASSERT_EQ(1, trees.size());
    EXPECT_EQ("first_root", trees[0].root);
}

TEST(ConfigTests, SelectReposWithNameFilter) {
    const auto trees = selected_trees({
        .config_file = config_scenario("nested_repositories.yml"),
        .find_paths = {},
        .root_patterns = {},
        .name_patterns = {"parent"},
    });
    ASSERT_EQ(1, trees.size());
    ASSERT_EQ(1, trees[0].repos.size());
    EXPECT_EQ("parent", trees[0].repos[0].name);
}

TEST(ConfigTests, SelectReposWithBothFilters) {
    const auto trees = selected_trees({
        .config_file = config_scenario("multiple_trees.yml"),
        .find_paths = {},
        .root_patterns = {"second*"},
        .name_patterns = {"*d"},
    });
    ASSERT_EQ(1, trees.size());
    EXPECT_EQ("second_root", trees[0].root);
    ASSERT_EQ(1, trees[0].repos.size());
    EXPECT_EQ("fd", trees[0].repos[0].name);
}

TEST(ConfigTests, SelectReposEmptyAfterFiltering) {
    const auto trees = selected_trees({
        .config_file = config_scenario("nested_repositories.yml"),
        .find_paths = {},
        .root_patterns = {},
        .name_patterns = {"nonexistent-repo-name"},
    });
    EXPECT_EQ(0, trees.size());
}

TEST(ConfigTests, SelectReposFromFindPaths) {
    test_utils::TempDir temp;

    const auto test_dir = temp.path() / "test_basic";
    fs::create_directories(test_dir);

    GitManager::init(test_dir.string(), "master");

    const auto trees = selected_trees({
        .find_paths = {test_dir.string()},
        .root_patterns = {},
        .name_patterns = {},
    });
    ASSERT_EQ(trees.size(), 1);
    EXPECT_EQ(trees[0].root, test_dir.string());
    ASSERT_EQ(trees[0].repos.size(), 1);
    EXPECT_EQ(trees[0].repos[0].name, ".");
}

TEST(ConfigTests, SelectReposFromFindPathsHonorsMaxDepth) {
    test_utils::TempDir temp;

    const auto root = temp.path() / "root";
    const auto child = root / "a" / "child";
    const auto grandchild = child / "b" / "grandchild";
    fs::create_directories(grandchild);

    GitManager::init(root.string(), "master");
    GitManager::init(child.string(), "master");
    GitManager::init(grandchild.string(), "master");

    const auto trees = selected_trees({
        .find_paths = {root.string()},
        .root_patterns = {},
        .name_patterns = {},
        .max_depth = 1,
    });
    ASSERT_EQ(trees.size(), 1);
    ASSERT_EQ(trees[0].repos.size(), 2);
    EXPECT_EQ(trees[0].repos[0].name, ".");
    EXPECT_EQ(trees[0].repos[1].name, "a/child");
}

TEST(ConfigTests, SelectReposFromMultipleFindPaths) {
    test_utils::TempDir temp;

    const auto test_dir1 = temp.path() / "test_basic";
    const auto test_dir2 = temp.path() / "test_nested";
    fs::create_directories(test_dir1);
    fs::create_directories(test_dir2);

    GitManager::init(test_dir1.string(), "master");
    GitManager::init(test_dir2.string(), "master");

    const auto trees = selected_trees({
        .find_paths = {test_dir1.string(), test_dir2.string()},
        .root_patterns = {},
        .name_patterns = {},
    });
    ASSERT_EQ(trees.size(), 2);
    EXPECT_EQ(trees[0].root, test_dir1.string());
    EXPECT_EQ(trees[1].root, test_dir2.string());
}

TEST(ConfigTests, SelectReposFromFindWithNameFilter) {
    test_utils::TempDir temp;

    const auto parent_dir = temp.path() / "parent";
    const auto test_dir1 = parent_dir / "test_basic";
    const auto test_dir2 = parent_dir / "test_nested";
    fs::create_directories(test_dir1);
    fs::create_directories(test_dir2);

    GitManager::init(test_dir1.string(), "master");
    GitManager::init(test_dir2.string(), "master");

    const auto trees = selected_trees({
        .find_paths = {parent_dir.string()},
        .root_patterns = {},
        .name_patterns = {"*basic*"},
    });
    ASSERT_EQ(trees.size(), 1);
    ASSERT_EQ(trees[0].repos.size(), 1);
    EXPECT_EQ(trees[0].repos[0].name, "test_basic");
}

TEST(ConfigTests, SelectReposFromFindInvalidPath) {
    TempDir temp;
    const fs::path nonexistent = temp.path() / "does-not-exist";
    EXPECT_THROW(
        selected_trees({
            .find_paths = {nonexistent.string()},
            .root_patterns = {},
            .name_patterns = {},
        }),
        std::runtime_error);
}

namespace {
void commit_scenario(
    const fs::path &repo_path,
    const std::string &name,
    const std::string &fixture) {
    fs::copy_file(
        config_scenario(fixture),
        repo_path / name,
        fs::copy_options::overwrite_existing);
    test_utils::commit(repo_path.string(), "commit " + name);
}
} // namespace

TEST(ConfigTests, GetConfigMissingLocalFileThrows) {
    EXPECT_THROW(
        get_config("definitely-missing-config.yml"),
        std::runtime_error);
}

TEST(ConfigTests, GetConfigRejectsMissingTrees) {
    EXPECT_TRUE(config_error(config_scenario("missing_trees.yml"))
                    .ends_with(": 'trees' sequence is missing"));
}

TEST(ConfigTests, GetConfigRejectsMalformedYaml) {
    EXPECT_TRUE(config_error(config_scenario("malformed_trees.yml"))
                    .ends_with("end of sequence flow not found"));
}

TEST(ConfigTests, GetConfigNamesWhatMakesAConfigInvalid) {
    const std::map<std::string, std::string> messages = {
        {
            "unknown_top_level_key.yml",
            "Unknown key 'version' in the top level",
        },
        {
            "unknown_tree_key.yml",
            "Unknown key 'path' in tree 'work'",
        },
        {
            "unknown_repo_key.yml",
            "Unknown key 'remote' in repository 'app' in tree 'work'",
        },
        {
            "unknown_remote_key.yml",
            "Unknown key 'pushurl' in remote 'origin' in repository 'app' in "
            "tree 'work'",
        },
        {
            "unknown_branch_key.yml",
            "Unknown key 'current' in branch 'master' in repository 'app' in "
            "tree 'work'",
        },
        {
            "repeated_top_level_key.yml",
            "Repeated key 'trees' in the top level",
        },
        {
            "repeated_tree_key.yml",
            "Repeated key 'repos' in tree 'work'",
        },
        {
            "repeated_repo_key.yml",
            "Repeated key 'remotes' in repository 'app' in tree 'work'",
        },
        {
            "repeated_remote_key.yml",
            "Repeated key 'url' in remote 'origin' in repository 'app' in tree "
            "'work'",
        },
        {
            "repeated_branch_key.yml",
            "Repeated key 'is_current' in branch 'master' in repository 'app' "
            "in tree 'work'",
        },
        {
            "repeated_remote.yml",
            "Duplicate remote 'origin' in repository 'app' in tree 'work'",
        },
        {
            "repeated_branch.yml",
            "Duplicate branch 'master' in repository 'app' in tree 'work'",
        },
        {
            "two_documents.yml",
            "more than one YAML document",
        },
        {
            "missing_remotes.yml",
            "'remotes' is missing in repository 'app' in tree 'work'",
        },
        {
            "null_remotes.yml",
            "'remotes' is not a sequence in repository 'app' in tree 'work'",
        },
        {
            "scalar_remotes.yml",
            "'remotes' is not a sequence in repository 'app' in tree 'work'",
        },
        {
            "scalar_branches.yml",
            "'branches' is not a sequence in repository 'app' in tree 'work'",
        },
        {
            "scalar_repo.yml",
            "repository 1 in tree 'work' is not a mapping",
        },
        {
            "null_root.yml",
            "'root' is null in tree 1",
        },
        {
            "null_repo_name.yml",
            "'name' is null in repository 1 in tree 'work'",
        },
        {
            "null_remote_name.yml",
            "'name' is null in remote 1 in repository 'app' in tree 'work'",
        },
        {
            "null_url.yml",
            "'url' is null in remote 'origin' in repository 'app' in tree "
            "'work'",
        },
        {
            "null_branch_name.yml",
            "'name' is null in branch 1 in repository 'app' in tree 'work'",
        },
        {
            "null_branch_remote.yml",
            "'remote' is null in branch 'master' in repository 'app' in tree "
            "'work'",
        },
        {
            "null_is_current.yml",
            "'is_current' is null in branch 'master' in repository 'app' in "
            "tree 'work'",
        },
        {
            "missing_url.yml",
            "'url' is missing in remote 'origin' in repository 'app' in tree "
            "'work'",
        },
        {
            "text_is_current.yml",
            "'is_current' is invalid in branch 'master' in repository 'app' in "
            "tree 'work'",
        },
    };
    for (const auto &[name, message] : messages) {
        const std::string config = config_scenario("invalid/" + name);
        const std::string error = config_error(config);
        EXPECT_TRUE(error.starts_with("Invalid config file " + config));
        EXPECT_TRUE(error.ends_with(": " + message)) << error;
    }
}

TEST(ConfigTests, GetConfigAcceptsMissingOptionalKeysAndEmptyValues) {
    const std::vector<Tree> trees = parse_config("optional_keys.yml");
    ASSERT_EQ(2, trees.size());
    EXPECT_FALSE(trees[0].has_repos);
    ASSERT_EQ(2, trees[1].repos.size());
    EXPECT_TRUE(trees[1].repos[0].remotes.empty());
    EXPECT_TRUE(trees[1].repos[0].branches.empty());
    EXPECT_EQ("null", trees[1].repos[1].name);
    EXPECT_EQ("", trees[1].repos[1].remotes.at(0).url);
}

TEST(ConfigTests, GetConfigRejectsPathTraversal) {
    TempDir temp;
    const fs::path repo = temp.path() / "infra";
    GitManager::init(repo.string(), "master");
    commit_scenario(repo, "repos.yml", "remote_single_repo.yml");

    for (const std::string &url : {
             file_url(repo),
             std::string("https://host.invalid/infra.git"),
             std::string("ssh://git@host.invalid/infra.git"),
             std::string("git@host.invalid:org/infra.git"),
         }) {
        EXPECT_TRUE(contains(
            config_error(url + "//../secret.yml"),
            "Invalid config path"))
            << url;
    }
}

TEST(ConfigTests, GetConfigFetchesFromRepoUrlAtRef) {
    TempDir temp;
    const fs::path repo = temp.path() / "infra";
    GitManager::init(repo.string(), "master");
    commit_scenario(repo, "repos.yml", "remote_single_repo.yml");
    test_utils::create_branch(repo.string(), "stable");
    commit_scenario(repo, "repos.yml", "local_repo.yml");

    const std::string source = file_url(repo) + "//repos.yml";
    EXPECT_EQ("demo", get_config(source + "?ref=stable").at(0).root);
    EXPECT_EQ("./repos", get_config(source).at(0).root);
}

TEST(ConfigTests, GetConfigReadsTheWorkingCopyOfALocalPath) {
    TempDir temp;
    for (const char *directory : {"infra", "git@host:infra"}) {
        const fs::path repo = temp.path() / directory;
        GitManager::init(repo.string(), "master");
        commit_scenario(repo, "repos.yml", "remote_single_repo.yml");
        fs::copy_file(
            config_scenario("local_repo.yml"),
            repo / "repos.yml",
            fs::copy_options::overwrite_existing);

        const std::vector<Tree> trees =
            get_config(repo.string() + "//repos.yml");
        ASSERT_EQ(1, trees.size());
        EXPECT_EQ("./repos", trees[0].root);
        EXPECT_EQ((fs::canonical(repo) / "repos").string(), trees[0].path);
    }
}
