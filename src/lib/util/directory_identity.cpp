#include "util/directory_identity.hpp"
#include <algorithm>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace {
bool is_missing(const fs::path &path) {
    std::error_code ec;
    return fs::status(path, ec).type() == fs::file_type::not_found;
}

fs::path without_trailing_slash(const fs::path &path) {
    return path.has_filename() ? path : path.parent_path();
}

fs::path resolve(const fs::path &path) {
    return without_trailing_slash(fs::weakly_canonical(path));
}
} // namespace

bool is_same_directory(const fs::path &lhs, const fs::path &rhs) {
    std::error_code ec;
    return fs::equivalent(lhs, rhs, ec) && !ec;
}

bool may_be_same_directory(const fs::path &lhs, const fs::path &rhs) {
    std::error_code ec;
    const bool same = fs::equivalent(lhs, rhs, ec);
    return ec ? !is_missing(lhs) && !is_missing(rhs) : same;
}

DirectoryIdentities::DirectoryIdentities(SameDirectory same)
    : same_(std::move(same)) {}

std::string DirectoryIdentities::identify(const fs::path &path) {
    return identify_resolved(resolve(path));
}

std::string DirectoryIdentities::identify_or_spell(const fs::path &path) {
    try {
        return identify(path);
    } catch (const fs::filesystem_error &) {
        const fs::path spelled =
            without_trailing_slash(fs::absolute(path).lexically_normal());
        const fs::path parent = identify_or_spell(spelled.parent_path());
        return (parent / spelled.filename()).string();
    }
}

std::vector<std::string> DirectoryIdentities::lineage(const fs::path &path) {
    std::vector<std::string> identities;
    for (fs::path directory = resolve(path); directory.has_relative_path();
         directory = directory.parent_path()) {
        identities.push_back(identify_resolved(directory));
    }
    return identities;
}

std::string DirectoryIdentities::identify_resolved(const fs::path &path) {
    if (!path.has_relative_path()) {
        return path.string();
    }
    const auto known = identities_.find(path.string());
    if (known != identities_.end()) {
        return known->second;
    }
    const std::string spelled =
        (fs::path(identify_resolved(path.parent_path())) / path.filename())
            .string();
    std::string identity = spelled;
    const bool exists = same_(spelled, spelled);
    if (exists) {
        std::error_code ec;
        auto &candidates =
            on_disk_by_write_time_[fs::last_write_time(spelled, ec)];
        const auto same =
            std::ranges::find_if(candidates, [&](const std::string &other) {
                return other == spelled || same_(other, spelled);
            });
        if (same == candidates.end()) {
            candidates.push_back(spelled);
        } else {
            identity = *same;
        }
    }
    identities_.emplace(path.string(), identity);
    return identity;
}
