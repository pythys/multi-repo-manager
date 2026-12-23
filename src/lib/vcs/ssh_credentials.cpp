#include "vcs/ssh_credentials.hpp"
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <git2.h>
#include <git2/sys/errors.h>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

std::string public_half(const fs::path &key) {
    return key.string() + ".pub";
}

bool is_public_key(const std::string &path) {
    constexpr std::string_view BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                        "abcdefghijklmnopqrstuvwxyz"
                                        "0123456789+/=";
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    const std::size_t separator = line.find(' ');
    if (separator == 0 || separator == std::string::npos) {
        return false;
    }
    const std::string data = line.substr(separator + 1);
    const std::size_t end = data.find_first_of(" \r");
    const std::size_t length = end == std::string::npos ? data.size() : end;
    return length > 0 && length % 4 == 0 &&
           data.find_first_not_of(BASE64) >= length;
}

bool is_key(const fs::path &path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec) &&
           fs::is_regular_file(public_half(path), ec) &&
           is_public_key(public_half(path));
}
} // namespace

std::vector<fs::path> find_ssh_keys(const fs::path &directory) {
    std::vector<fs::path> keys;
    std::error_code ec;
    for (fs::directory_iterator entry(directory, ec), end; !ec && entry != end;
         entry.increment(ec)) {
        if (is_key(entry->path())) {
            keys.push_back(entry->path());
        }
    }
    std::ranges::sort(keys);
    return keys;
}

SshCredentials::SshCredentials(std::vector<fs::path> keys)
    : keys_(std::move(keys)) {}

int SshCredentials::offer_next(git_credential **out, const char *username) {
    if (!std::exchange(agent_offered_, true)) {
        return git_credential_ssh_key_from_agent(out, username);
    }
    if (next_key_ < keys_.size()) {
        const fs::path &key = keys_.at(next_key_++);
        return git_credential_ssh_key_new(
            out,
            username,
            public_half(key).c_str(),
            key.string().c_str(),
            nullptr);
    }
    std::string message = "SSH authentication failed, tried ssh-agent";
    for (const auto &key : keys_) {
        message += ", " + key.string();
    }
    git_error_set_str(GIT_ERROR_SSH, message.c_str());
    return GIT_EAUTH;
}
