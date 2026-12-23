#include "util/unique_directory.hpp"
#include <random>
#include <system_error>

namespace {
namespace fs = std::filesystem;

fs::path create_unique(const fs::path &parent, const std::string &prefix) {
    fs::create_directories(parent);
    std::random_device random;
    while (true) {
        const fs::path path = parent / (prefix + std::to_string(random()) +
                                        std::to_string(random()));
        if (fs::create_directory(path)) {
            return path;
        }
    }
}
} // namespace

UniqueDirectory::UniqueDirectory(
    const fs::path &parent,
    const std::string &prefix)
    : path_(create_unique(parent, prefix)) {}

UniqueDirectory::~UniqueDirectory() {
    std::error_code ec;
    fs::remove_all(path_, ec);
}

const fs::path &UniqueDirectory::path() const {
    return path_;
}
