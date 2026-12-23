#include "util/common.hpp"
#include "util/cancellation.hpp"
#include "util/unique_directory.hpp"
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {
namespace fs = std::filesystem;

constexpr const char *STAGING_PREFIX = ".mrm-save-";

void require_open(const std::ofstream &file, const std::string &path) {
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open file for writing: " + path);
    }
}

void write_and_close(
    std::ofstream file,
    const std::string &path,
    const std::string &content) {
    file << content;
    file.close();
    if (file.fail()) {
        throw std::runtime_error("Failed to write to file: " + path);
    }
}

fs::path follow_links(fs::path path) {
    while (fs::is_symlink(path)) {
        path = path.parent_path() / fs::read_symlink(path);
    }
    return path;
}

void replace_file(
    const std::string &path,
    const fs::file_status &status,
    const std::string &content) {
    const fs::path target = follow_links(fs::absolute(path));
    if (fs::exists(status)) {
        require_open(std::ofstream(target, std::ios::app), path);
    }
    if (!fs::is_directory(target.parent_path())) {
        throw std::runtime_error("Failed to open file for writing: " + path);
    }

    const CancelListener clean_up_first([](CancelLevel) {});
    const UniqueDirectory staging(target.parent_path(), STAGING_PREFIX);
    const fs::path staged = staging.path() / target.filename();
    std::ofstream file(staged);
    require_open(file, path);
    if (fs::exists(status) &&
        fs::status(staged).permissions() != status.permissions()) {
        fs::permissions(staged, status.permissions());
    }
    write_and_close(std::move(file), path, content);
    throw_if_cancelled();
    fs::rename(staged, target);
}
} // namespace

std::string
construct_repo_path(const std::string &root, const std::string &name) {
    return (std::filesystem::path(root) / name).string();
}

void write_file(const std::string &path, const std::string &content) {
    try {
        const fs::file_status status = fs::status(path);
        if (!fs::exists(status) || fs::is_regular_file(status)) {
            replace_file(path, status, content);
            return;
        }
        std::ofstream file(path);
        require_open(file, path);
        write_and_close(std::move(file), path, content);
    } catch (const fs::filesystem_error &e) {
        throw std::runtime_error(
            "Failed to write to file: " + path + ": " + e.code().message());
    }
}
