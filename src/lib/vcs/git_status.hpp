#ifndef SRC_LIB_VCS_GIT_STATUS_HPP_
#define SRC_LIB_VCS_GIT_STATUS_HPP_

#include <git2.h>
#include <string>
#include <vector>

void append_status_lines(
    const git_status_entry &entry,
    std::vector<std::string> &status_lines);

#endif // SRC_LIB_VCS_GIT_STATUS_HPP_
