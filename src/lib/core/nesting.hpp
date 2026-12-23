#ifndef SRC_LIB_CORE_NESTING_HPP_
#define SRC_LIB_CORE_NESTING_HPP_

#include <optional>
#include <set>
#include <string>

std::optional<std::string>
find_enclosing(const std::set<std::string> &repos, const std::string &repo);

int repo_depth(const std::set<std::string> &repos, const std::string &repo);

#endif // SRC_LIB_CORE_NESTING_HPP_
