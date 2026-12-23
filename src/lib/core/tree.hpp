#ifndef SRC_LIB_CORE_TREE_HPP_
#define SRC_LIB_CORE_TREE_HPP_

#include <string>
#include <vector>

struct Remote {
    std::string name;
    std::string url;
};

struct Branch {
    std::string name;
    std::string remote;
    bool is_current;
};

struct Repo {
    std::string name;
    std::vector<Remote> remotes;
    std::vector<Branch> branches;
};

struct Tree {
    std::string root;
    std::vector<Repo> repos;
    std::string path = {}; // NOLINT(readability-redundant-member-init)
    bool has_repos = true;
};

struct RepoStatus {
    std::vector<std::string> messages;
    bool has_changes = false;
};

const Branch *find_current_branch(const std::vector<Branch> &branches);

#endif // SRC_LIB_CORE_TREE_HPP_
