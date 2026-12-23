#ifndef SRC_LIB_VCS_SSH_CREDENTIALS_HPP_
#define SRC_LIB_VCS_SSH_CREDENTIALS_HPP_

#include <cstddef>
#include <filesystem>
#include <git2.h>
#include <vector>

std::vector<std::filesystem::path>
find_ssh_keys(const std::filesystem::path &directory);

class SshCredentials {
  public:
    explicit SshCredentials(std::vector<std::filesystem::path> keys);

    int offer_next(git_credential **out, const char *username);

  private:
    std::vector<std::filesystem::path> keys_;
    std::size_t next_key_ = 0;
    bool agent_offered_ = false;
};

#endif // SRC_LIB_VCS_SSH_CREDENTIALS_HPP_
