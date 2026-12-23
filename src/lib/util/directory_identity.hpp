#ifndef SRC_LIB_UTIL_DIRECTORY_IDENTITY_HPP_
#define SRC_LIB_UTIL_DIRECTORY_IDENTITY_HPP_

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

bool is_same_directory(
    const std::filesystem::path &lhs,
    const std::filesystem::path &rhs);

bool may_be_same_directory(
    const std::filesystem::path &lhs,
    const std::filesystem::path &rhs);

class DirectoryIdentities {
  public:
    using SameDirectory = std::function<
        bool(const std::filesystem::path &, const std::filesystem::path &)>;

    explicit DirectoryIdentities(SameDirectory same = is_same_directory);

    std::string identify(const std::filesystem::path &path);
    std::string identify_or_spell(const std::filesystem::path &path);
    std::vector<std::string> lineage(const std::filesystem::path &path);

  private:
    std::string identify_resolved(const std::filesystem::path &path);

    SameDirectory same_;
    std::map<std::string, std::string> identities_;
    std::map<std::filesystem::file_time_type, std::vector<std::string>>
        on_disk_by_write_time_;
};

#endif // SRC_LIB_UTIL_DIRECTORY_IDENTITY_HPP_
