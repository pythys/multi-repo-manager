#include "persistence/config.hpp"
#include "core/nesting.hpp"
#include "persistence/discovery.hpp"
#include "persistence/duplicates.hpp"
#include "util/cancellation.hpp"
#include "util/constants.hpp"
#include "util/signals_blocked.hpp"
#include "util/unique_directory.hpp"
#include "vcs/git_manager.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#include <yaml-cpp/yaml.h>

namespace {
namespace fs = std::filesystem;

struct ItemKind {
    std::string title;
    std::string label_key;
    std::set<std::string> keys;
};

[[noreturn]] void reject_key(
    const std::string &problem,
    const std::string &key,
    const std::string &where) {
    throw std::runtime_error(problem + " key '" + key + "' in " + where);
}

void check_keys(
    const YAML::Node &node,
    const std::set<std::string> &known,
    const std::string &where) {
    if (!node.IsMap()) {
        throw std::runtime_error(where + " is not a mapping");
    }
    std::set<std::string> seen;
    for (const auto &entry : node) {
        const std::string &key = entry.first.Scalar();
        if (!known.contains(key)) {
            reject_key("Unknown", key, where);
        }
        if (!seen.insert(key).second) {
            reject_key("Repeated", key, where);
        }
    }
}

template <typename T>
T read_scalar(
    const YAML::Node &node,
    const std::string &key,
    const std::string &where) {
    const auto fail = [&](const std::string &problem) {
        return std::runtime_error("'" + key + "' is " + problem + where);
    };
    const YAML::Node value = node[key];
    if (!value.IsDefined()) {
        throw fail("missing in ");
    }
    if (value.IsNull()) {
        throw fail("null in ");
    }
    T result{};
    if (!YAML::convert<T>::decode(value, result)) {
        throw fail("invalid in ");
    }
    return result;
}

std::string label_item(
    const YAML::Node &node,
    const ItemKind &kind,
    std::size_t position,
    const std::string &parent) {
    const YAML::Node label =
        node.IsMap() ? node[kind.label_key] : YAML::Node(YAML::NodeType::Null);
    const std::string name = label.IsDefined() && label.IsScalar()
                                 ? "'" + label.Scalar() + "'"
                                 : std::to_string(position);
    return kind.title + " " + name + parent;
}

template <typename Convert>
auto read_items(
    const YAML::Node &nodes,
    const ItemKind &kind,
    const std::string &parent,
    Convert convert) {
    std::vector<decltype(convert(nodes, parent))> items;
    for (const auto &node : nodes) {
        const std::string where =
            label_item(node, kind, items.size() + 1, parent);
        check_keys(node, kind.keys, where);
        items.push_back(convert(node, where));
    }
    return items;
}

template <typename Convert>
auto read_unique_items(
    const YAML::Node &nodes,
    const ItemKind &kind,
    const std::string &parent,
    Convert convert) {
    auto items = read_items(nodes, kind, parent, convert);
    std::set<std::string> names;
    for (const auto &item : items) {
        if (!names.insert(item.name).second) {
            throw std::runtime_error(
                "Duplicate " + kind.title + " '" + item.name + "'" + parent);
        }
    }
    return items;
}

void check_optional_sequence(
    const YAML::Node &node,
    const std::string &key,
    const std::string &where) {
    const YAML::Node value = node[key];
    if (value.IsDefined() && !value.IsNull() && !value.IsSequence()) {
        throw std::runtime_error("'" + key + "' is not a sequence in " + where);
    }
}

Remote to_remote(const YAML::Node &node, const std::string &where) {
    return Remote{
        .name = read_scalar<std::string>(node, "name", where),
        .url = read_scalar<std::string>(node, "url", where),
    };
}

Branch to_branch(const YAML::Node &node, const std::string &where) {
    return Branch{
        .name = read_scalar<std::string>(node, "name", where),
        .remote = read_scalar<std::string>(node, "remote", where),
        .is_current = read_scalar<bool>(node, "is_current", where),
    };
}

Repo to_repo(const YAML::Node &node, const std::string &where) {
    const ItemKind remote{
        .title = "remote",
        .label_key = "name",
        .keys = {"name", "url"},
    };
    const ItemKind branch{
        .title = "branch",
        .label_key = "name",
        .keys = {"name", "remote", "is_current"},
    };
    const auto name = read_scalar<std::string>(node, "name", where);
    const YAML::Node remotes = node["remotes"];
    if (!remotes.IsDefined()) {
        throw std::runtime_error("'remotes' is missing in " + where);
    }
    if (!remotes.IsSequence()) {
        throw std::runtime_error("'remotes' is not a sequence in " + where);
    }
    check_optional_sequence(node, "branches", where);
    const std::string parent = " in " + where;
    return Repo{
        .name = name,
        .remotes = read_unique_items(remotes, remote, parent, to_remote),
        .branches =
            read_unique_items(node["branches"], branch, parent, to_branch),
    };
}

Tree to_tree(const YAML::Node &node, const std::string &where) {
    const ItemKind repo{
        .title = "repository",
        .label_key = "name",
        .keys = {"name", "remotes", "branches"},
    };
    const auto root = read_scalar<std::string>(node, "root", where);
    check_optional_sequence(node, "repos", where);
    const YAML::Node repos = node["repos"];
    return {
        .root = root,
        .repos = read_items(repos, repo, " in " + where, to_repo),
        .has_repos = repos.IsDefined() && repos.IsSequence(),
    };
}

void validate_unique_repos(const std::vector<Tree> &trees) {
    std::set<RepoKey> declared;
    for (const auto &tree : trees) {
        for (const auto &repo : tree.repos) {
            if (!declared.insert(RepoKey{.root = tree.root, .name = repo.name})
                     .second) {
                throw std::runtime_error(
                    "Duplicate repository '" + repo.name + "' in tree '" +
                    tree.root + "'");
            }
        }
    }
}

std::vector<Tree> parse_config_strict(const std::string &yaml) {
    const std::vector<YAML::Node> documents = YAML::LoadAll(yaml);
    if (documents.size() > 1) {
        throw std::runtime_error("more than one YAML document");
    }
    const YAML::Node config =
        documents.empty() ? YAML::Node() : documents.front();
    const ItemKind tree{
        .title = "tree",
        .label_key = "root",
        .keys = {"root", "repos"},
    };
    if (config.IsMap()) {
        check_keys(config, {"trees"}, "the top level");
    }
    const YAML::Node nodes = config.IsMap() ? config["trees"] : YAML::Node();
    if (!nodes.IsDefined() || !nodes.IsSequence()) {
        throw std::runtime_error("'trees' sequence is missing");
    }
    std::vector<Tree> trees = read_items(nodes, tree, "", to_tree);
    validate_unique_repos(trees);
    return trees;
}

struct RemoteConfigSpec {
    std::string repo_url;
    std::string path;
    std::string ref;
};

bool has_scheme(const std::string &value) {
    const std::size_t end = value.find("://");
    return end != std::string::npos && end > 1 &&
           std::ranges::all_of(value.substr(0, end), [](unsigned char letter) {
               return std::isalnum(letter) != 0 || letter == '+' ||
                      letter == '-' || letter == '.';
           });
}

bool has_user_and_host(const std::string &value) {
    const std::size_t at = value.find('@');
    const std::size_t colon = value.find(':');
    return at > 0 && at < colon && colon < value.find('/');
}

std::optional<RemoteConfigSpec> parse_remote_config(const std::string &value) {
    const bool scheme = has_scheme(value);
    if (!scheme && !has_user_and_host(value)) {
        return std::nullopt;
    }

    const std::size_t separator =
        value.find("//", scheme ? value.find("://") + 3 : 0);
    if (separator == std::string::npos) {
        return std::nullopt;
    }

    RemoteConfigSpec spec;
    spec.repo_url = value.substr(0, separator);
    std::string remainder = value.substr(separator + 2);

    const std::size_t query = remainder.find('?');
    if (query != std::string::npos) {
        const std::string params = remainder.substr(query + 1);
        remainder = remainder.substr(0, query);
        const std::string ref_key = "ref=";
        if (params.starts_with(ref_key)) {
            spec.ref = params.substr(ref_key.size());
        }
    }
    spec.path = remainder;

    if (spec.repo_url.empty() || spec.path.empty()) {
        return std::nullopt;
    }
    return spec;
}

bool is_safe_path(const std::string &path) {
    const fs::path candidate(path);
    if (candidate.is_absolute()) {
        return false;
    }
    return std::ranges::none_of(candidate, [](const fs::path &part) {
        return part == "..";
    });
}

std::string fetch_remote_config(const RemoteConfigSpec &spec) {
    if (!is_safe_path(spec.path)) {
        throw std::runtime_error(
            "Invalid config path in remote config: " + spec.path);
    }

    const CancelNotice notice;
    const SignalsBlocked left_to_the_watcher;
    const UniqueDirectory temporary(fs::temp_directory_path(), "mrm-config-");
    fs::path clone = temporary.path() / "shallow";
    try {
        GitManager::clone(spec.repo_url, clone.string(), 1, spec.ref);
    } catch (const std::exception &) {
        throw_if_cancelled();
        clone = temporary.path() / "full";
        GitManager::clone(spec.repo_url, clone.string(), 0, spec.ref);
    }

    const fs::path config_path = clone / spec.path;
    std::ifstream file(config_path);
    if (!file.is_open()) {
        throw std::runtime_error(
            "Config file '" + spec.path + "' not found in " + spec.repo_url);
    }
    return std::string(
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>());
}

std::string read_config_text(
    const std::string &config_file,
    const std::optional<RemoteConfigSpec> &remote) {
    if (remote) {
        std::string text = fetch_remote_config(*remote);
        throw_if_cancelled();
        return text;
    }

    std::error_code ec;
    if (!std::filesystem::exists(config_file, ec)) {
        throw std::runtime_error(
            "Config file not found: " + config_file +
            "\nUse --config <file>, --find <paths>, or run `mrm find "
            "--save` to create one.");
    }

    std::ifstream file(config_file);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open config file: " + config_file);
    }
    return std::string(
        std::istreambuf_iterator<char>(file),
        std::istreambuf_iterator<char>());
}

std::set<std::string> names_of(const std::vector<Repo> &repos) {
    std::set<std::string> names;
    for (const auto &repo : repos) {
        names.insert(repo.name);
    }
    return names;
}

using EnclosedRepos = std::map<std::optional<std::string>, std::vector<Repo>>;

void add_enclosed(
    const EnclosedRepos &enclosed,
    const std::optional<std::string> &enclosing,
    std::vector<Repo> &listed) {
    const auto repos = enclosed.find(enclosing);
    if (repos == enclosed.end()) {
        return;
    }
    for (const auto &repo : repos->second) {
        listed.push_back(repo);
        add_enclosed(enclosed, repo.name, listed);
    }
}

std::vector<Tree> filter_trees_by_depth(
    const std::vector<Tree> &trees,
    int min_depth,
    int max_depth) {
    if (min_depth <= 0 && max_depth == UNLIMITED_DEPTH) {
        return trees;
    }

    std::vector<Tree> filtered;
    for (const auto &tree : trees) {
        const std::set<std::string> names = names_of(tree.repos);
        Tree filtered_tree = tree;
        filtered_tree.repos.clear();
        for (const auto &repo : tree.repos) {
            const int depth = repo_depth(names, repo.name);
            if (depth >= min_depth && depth <= max_depth) {
                filtered_tree.repos.push_back(repo);
            }
        }

        if (!filtered_tree.repos.empty()) {
            filtered.push_back(std::move(filtered_tree));
        }
    }
    return filtered;
}

fs::path config_directory(const std::string &config_file) {
    return fs::weakly_canonical(fs::absolute(config_file).parent_path());
}

std::string resolve_root(const fs::path &directory, const std::string &root) {
    return normalize_path((directory / root).string());
}

bool root_matches_pattern(const std::string &root, const std::string &pattern) {
    std::size_t root_index = 0;
    std::size_t pattern_index = 0;
    std::size_t star_index = std::string::npos;
    std::size_t match_index = 0;

    while (root_index < root.size()) {
        const bool char_matches =
            pattern_index < pattern.size() &&
            (pattern.at(pattern_index) == '?' ||
             pattern.at(pattern_index) == root.at(root_index));
        if (char_matches) {
            ++pattern_index;
            ++root_index;
            continue;
        }
        const bool is_star =
            pattern_index < pattern.size() && pattern.at(pattern_index) == '*';
        if (is_star) {
            star_index = pattern_index++;
            match_index = root_index;
            continue;
        }
        if (star_index == std::string::npos) {
            return false;
        }
        pattern_index = star_index + 1;
        root_index = ++match_index;
    }

    while (pattern_index < pattern.size() && pattern.at(pattern_index) == '*') {
        ++pattern_index;
    }
    return pattern_index == pattern.size();
}
} // namespace

std::string make_config(const std::vector<Tree> &trees) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "trees" << YAML::Value << YAML::BeginSeq;
    for (const auto &tree : trees) {
        out << YAML::BeginMap;
        out << YAML::Key << "root" << YAML::Value << tree.root;
        out << YAML::Key << "repos" << YAML::Value << YAML::BeginSeq;
        for (const auto &repo : tree.repos) {
            out << YAML::BeginMap;
            out << YAML::Key << "name" << YAML::Value << repo.name;
            out << YAML::Key << "remotes" << YAML::Value << YAML::BeginSeq;
            for (const auto &remote : repo.remotes) {
                out << YAML::BeginMap;
                out << YAML::Key << "name" << YAML::Value << remote.name;
                out << YAML::Key << "url" << YAML::Value << remote.url;
                out << YAML::EndMap;
            }
            out << YAML::EndSeq;
            out << YAML::Key << "branches" << YAML::Value << YAML::BeginSeq;
            for (const auto &branch : repo.branches) {
                out << YAML::BeginMap;
                out << YAML::Key << "name" << YAML::Value << branch.name;
                out << YAML::Key << "remote" << YAML::Value << branch.remote;
                out << YAML::Key << "is_current" << YAML::Value
                    << branch.is_current;
                out << YAML::EndMap;
            }
            out << YAML::EndSeq;
            out << YAML::EndMap;
        }
        out << YAML::EndSeq;
        out << YAML::EndMap;
    }
    out << YAML::EndSeq;
    out << YAML::EndMap;

    return out.c_str();
}

std::string make_config_file(const std::vector<Tree> &trees) {
    std::string config = make_config(trees);
    if (!config.ends_with('\n')) {
        config += '\n';
    }
    return config;
}

std::string
root_relative_to(const std::string &config_file, const std::string &root) {
    const fs::path given(root);
    if (given.is_absolute()) {
        return given.generic_string();
    }
    const fs::path path = resolve_root(fs::current_path(), root);
    const fs::path relative =
        path.lexically_relative(config_directory(config_file));
    return (relative.empty() ? path : relative).generic_string();
}

std::vector<Tree> get_config(const std::string &config_file) {
    return load_config_strict(config_file).trees;
}

ConfigDocument load_config_strict(const std::string &config_file) {
    const auto remote = parse_remote_config(config_file);
    std::string text = read_config_text(config_file, remote);
    try {
        std::vector<Tree> trees = parse_config_strict(text);
        const fs::path directory =
            remote ? fs::current_path() : config_directory(config_file);
        for (auto &tree : trees) {
            tree.path = resolve_root(directory, tree.root);
        }
        return ConfigDocument{
            .path = remote ? remote->path : config_file,
            .text = std::move(text),
            .trees = std::move(trees),
        };
    } catch (const std::exception &e) {
        throw InvalidConfig(
            "Invalid config file " + config_file + ": " + e.what());
    }
}

std::vector<Tree> list_parents_first(std::vector<Tree> trees) {
    for (auto &tree : trees) {
        const std::set<std::string> names = names_of(tree.repos);
        EnclosedRepos enclosed;
        for (const auto &repo : tree.repos) {
            enclosed[find_enclosing(names, repo.name)].push_back(repo);
        }
        tree.repos.clear();
        add_enclosed(enclosed, std::nullopt, tree.repos);
    }
    return trees;
}

std::vector<Tree> filter_trees_by_root(
    const std::vector<Tree> &trees,
    const std::vector<std::string> &root_patterns) {
    if (root_patterns.empty()) {
        return trees;
    }

    std::vector<Tree> filtered;
    for (const auto &tree : trees) {
        const bool matches =
            std::ranges::any_of(root_patterns, [&](const std::string &pattern) {
                return root_matches_pattern(tree.root, pattern);
            });
        if (matches) {
            filtered.push_back(tree);
        }
    }
    return filtered;
}

std::vector<Tree> filter_trees_by_name(
    const std::vector<Tree> &trees,
    const std::vector<std::string> &name_patterns) {
    if (name_patterns.empty()) {
        return trees;
    }

    std::vector<Tree> filtered;
    for (const auto &tree : trees) {
        Tree filtered_tree = tree;
        filtered_tree.repos.clear();

        for (const auto &repo : tree.repos) {
            const bool matches = std::ranges::any_of(
                name_patterns,
                [&](const std::string &pattern) {
                    return root_matches_pattern(repo.name, pattern);
                });
            if (matches) {
                filtered_tree.repos.push_back(repo);
            }
        }

        if (!filtered_tree.repos.empty()) {
            filtered.push_back(filtered_tree);
        }
    }

    return filtered;
}

Selection select_repos(const RepositorySelector &selector) {
    Selection selection;
    if (selector.find_paths.empty()) {
        const std::vector<Tree> declared = get_config(selector.config_file);
        DirectoryIdentities identities;
        selection.duplicates = find_duplicates(declared, identities);
        selection.trees = filter_trees_by_depth(
            declared,
            selector.min_depth,
            selector.max_depth);
    } else {
        std::vector<Tree> roots;
        for (const auto &path : selector.find_paths) {
            std::error_code ec;
            if (!std::filesystem::exists(path, ec) || ec) {
                throw std::runtime_error("Path not found: " + path);
            }
            const std::string root = normalize_path(path);
            roots.push_back(
                Tree{
                    .root = root,
                    .repos = {},
                    .path = resolve_root(fs::current_path(), root),
                });
        }
        selection.trees = list_directories_once(roots, [&](const Tree &tree) {
            return find_repos(
                tree.root,
                selector.min_depth,
                selector.max_depth);
        });
    }

    selection.trees = filter_trees_by_name(
        filter_trees_by_root(selection.trees, selector.root_patterns),
        selector.name_patterns);
    selection.duplicates =
        keep_errors_of(selection.duplicates, selection.trees);
    return selection;
}
