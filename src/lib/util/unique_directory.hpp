#ifndef SRC_LIB_UTIL_UNIQUE_DIRECTORY_HPP_
#define SRC_LIB_UTIL_UNIQUE_DIRECTORY_HPP_

#include <filesystem>
#include <string>

class UniqueDirectory {
  public:
    UniqueDirectory(
        const std::filesystem::path &parent,
        const std::string &prefix);
    ~UniqueDirectory();

    UniqueDirectory(const UniqueDirectory &) = delete;
    UniqueDirectory &operator=(const UniqueDirectory &) = delete;

    const std::filesystem::path &path() const;

  private:
    std::filesystem::path path_;
};

#endif // SRC_LIB_UTIL_UNIQUE_DIRECTORY_HPP_
