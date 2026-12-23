#include "vcs/git_status.hpp"
#include <array>
#include <git2.h>
#include <string>
#include <vector>

void append_status_lines(
    const git_status_entry &entry,
    std::vector<std::string> &status_lines) {
    const git_diff_delta *head_to_index = entry.head_to_index;
    const git_diff_delta *index_to_workdir = entry.index_to_workdir;
    struct StatusRule {
        unsigned int flag;
        const char *label;
        const git_diff_delta *delta;
    };
    const std::array<StatusRule, 11> rules = {
        {
            {
                .flag = GIT_STATUS_INDEX_NEW,
                .label = "New file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_MODIFIED,
                .label = "Modified file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_DELETED,
                .label = "Deleted file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_RENAMED,
                .label = "Renamed file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_INDEX_TYPECHANGE,
                .label = "Type-changed file staged: ",
                .delta = head_to_index,
            },
            {
                .flag = GIT_STATUS_WT_NEW,
                .label = "New file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_MODIFIED,
                .label = "Modified file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_DELETED,
                .label = "Deleted file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_RENAMED,
                .label = "Renamed file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_WT_TYPECHANGE,
                .label = "Type-changed file: ",
                .delta = index_to_workdir,
            },
            {
                .flag = GIT_STATUS_CONFLICTED,
                .label = "Conflicted file: ",
                .delta = index_to_workdir,
            },
        },
    };
    for (const auto &rule : rules) {
        if (entry.status & rule.flag) {
            std::string path = "<unknown>";
            if (rule.delta) {
                if (rule.delta->new_file.path) {
                    path = rule.delta->new_file.path;
                } else if (rule.delta->old_file.path) {
                    path = rule.delta->old_file.path;
                }
            }
            status_lines.emplace_back(std::string(rule.label) + path);
        }
    }
}
