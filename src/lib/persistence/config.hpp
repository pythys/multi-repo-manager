#ifndef SRC_LIB_PERSISTENCE_CONFIG_HPP_
#define SRC_LIB_PERSISTENCE_CONFIG_HPP_

#include "core/tree.hpp"
#include "persistence/duplicates.hpp"
#include "util/command_options.hpp"
#include <stdexcept>
#include <string>
#include <vector>

std::string make_config(const std::vector<Tree> &trees);

struct ConfigDocument {
    std::string path;
    std::string text;
    std::vector<Tree> trees;
};

std::string
root_relative_to(const std::string &config_file, const std::string &root);

std::string make_config_file(const std::vector<Tree> &trees);

class InvalidConfig : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

ConfigDocument load_config_strict(const std::string &config_file);

std::vector<Tree> get_config(const std::string &config_file);

std::vector<Tree> list_parents_first(std::vector<Tree> trees);

std::vector<Tree> filter_trees_by_root(
    const std::vector<Tree> &trees,
    const std::vector<std::string> &root_patterns);

std::vector<Tree> filter_trees_by_name(
    const std::vector<Tree> &trees,
    const std::vector<std::string> &name_patterns);

struct Selection {
    std::vector<Tree> trees;
    RepoErrors duplicates;
};

Selection select_repos(const RepositorySelector &selector);

#endif // SRC_LIB_PERSISTENCE_CONFIG_HPP_
