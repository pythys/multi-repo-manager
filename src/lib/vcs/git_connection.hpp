#ifndef SRC_LIB_VCS_GIT_CONNECTION_HPP_
#define SRC_LIB_VCS_GIT_CONNECTION_HPP_

#include "vcs/ssh_credentials.hpp"
#include <filesystem>
#include <git2.h>
#include <string>
#include <vector>

std::vector<std::filesystem::path> home_ssh_keys();

struct Connection {
    SshCredentials credentials{home_ssh_keys()};
    bool cancelled = false;
};

void check_connection(
    int error_code,
    const Connection &connection,
    const std::string &message);

git_remote_callbacks fetch_callbacks(Connection *connection);

git_remote_callbacks push_callbacks(Connection *connection);

#endif // SRC_LIB_VCS_GIT_CONNECTION_HPP_
