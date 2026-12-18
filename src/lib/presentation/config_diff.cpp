#include "presentation/config_diff.hpp"
#include <algorithm>
#include <cstddef>
#include <git2.h>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <yaml-cpp/yaml.h>

namespace {
constexpr std::string_view kBold = "\x1b[1m";
constexpr std::string_view kRed = "\x1b[31m";
constexpr std::string_view kGreen = "\x1b[32m";
constexpr std::string_view kCyan = "\x1b[36m";
constexpr std::string_view kReset = "\x1b[m";

struct Span {
    int begin;
    int end;

    bool contains(int line) const {
        return line >= begin && line < end;
    }
};

struct RepoSpan {
    std::string name;
    Span lines;
};

struct TreeSpan {
    std::string root;
    Span lines;
    std::vector<RepoSpan> repos;
};

std::vector<std::string> split_lines(const std::string &text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        lines.push_back(line);
    }
    return lines;
}

std::string_view trim(std::string_view line) {
    constexpr std::string_view blanks = " \t\r";
    const std::size_t first = line.find_first_not_of(blanks);
    if (first == std::string_view::npos) {
        return {};
    }
    return line.substr(first, line.find_last_not_of(blanks) - first + 1);
}

int next_start(const std::vector<int> &starts, int begin, int fallback) {
    int end = fallback;
    for (const int start : starts) {
        if (start > begin) {
            end = std::min(end, start);
        }
    }
    return end;
}

class ConfigOutline {
  public:
    explicit ConfigOutline(const std::string &text)
        : lines_(split_lines(text)) {
        const YAML::Node config = YAML::Load(text);
        const YAML::Node trees = config["trees"];
        const int trees_end =
            value_end(config, "trees", static_cast<int>(lines_.size()));
        for (const auto &[tree, span] : items(trees, trees_end)) {
            TreeSpan entry{
                .root = tree["root"].as<std::string>(),
                .lines = span,
                .repos = {},
            };
            const int repos_end = value_end(tree, "repos", span.end);
            for (const auto &[repo, lines] : items(tree["repos"], repos_end)) {
                entry.repos.push_back(
                    RepoSpan{
                        .name = repo["name"].as<std::string>(),
                        .lines = lines,
                    });
            }
            trees_.push_back(std::move(entry));
        }
    }

    std::string heading(int line) const {
        const auto has_line = [line](const auto &entry) {
            return entry.lines.contains(line);
        };
        const auto tree = std::ranges::find_if(trees_, has_line);
        if (tree == trees_.end()) {
            return {};
        }
        const auto repo = std::ranges::find_if(tree->repos, has_line);
        std::string heading = repo == tree->repos.end()
                                  ? tree->root
                                  : tree->root + "/" + repo->name;
        std::ranges::replace_if(
            heading,
            [](unsigned char ch) { return ch < ' ' || ch == '\x7f'; },
            '?');
        return heading;
    }

  private:
    std::string_view content(int line) const {
        return trim(lines_.at(static_cast<std::size_t>(line)));
    }

    static int
    value_end(const YAML::Node &map, const std::string &key, int fallback) {
        std::vector<int> starts;
        for (const auto &entry : map) {
            starts.push_back(entry.first.Mark().line);
        }
        const YAML::Node value = map[key];
        return value.IsDefined()
                   ? next_start(starts, value.Mark().line, fallback)
                   : fallback;
    }

    std::vector<std::pair<YAML::Node, Span>>
    items(const YAML::Node &sequence, int sequence_end) const {
        std::vector<int> starts;
        for (const auto &item : sequence) {
            int start = item.Mark().line;
            if (start > 0 && content(start - 1) == "-") {
                --start;
            }
            starts.push_back(start);
        }

        std::vector<std::pair<YAML::Node, Span>> result;
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const int begin = starts.at(i);
            int end = next_start(starts, begin, sequence_end);
            while (end > begin && is_filler(end - 1)) {
                --end;
            }
            result.emplace_back(sequence[i], Span{.begin = begin, .end = end});
        }
        return result;
    }

    bool is_filler(int line) const {
        const std::string_view text = content(line);
        return text.empty() || text.starts_with('#');
    }

    std::vector<std::string> lines_;
    std::vector<TreeSpan> trees_;
};

void check(int code) {
    if (code < 0) {
        const git_error *error = git_error_last();
        throw std::runtime_error(
            std::string("Failed to generate diff: ") +
            (error ? error->message : "unknown error"));
    }
}

using Patch = std::unique_ptr<git_patch, decltype(&git_patch_free)>;

Patch make_patch(
    const std::string &path,
    const std::string &before,
    const std::string &after) {
    git_diff_options options;
    check(git_diff_options_init(&options, GIT_DIFF_OPTIONS_VERSION));
    options.flags = GIT_DIFF_FORCE_TEXT;
    options.context_lines = 3;
    options.old_prefix = "a";
    options.new_prefix = "b";

    git_patch *patch = nullptr;
    check(git_patch_from_buffers(
        &patch,
        before.data(),
        before.size(),
        path.c_str(),
        after.data(),
        after.size(),
        path.c_str(),
        &options));
    return {patch, git_patch_free};
}

std::string file_header(git_patch *patch) {
    git_buf buffer = GIT_BUF_INIT_CONST(nullptr, 0);
    check(git_patch_to_buf(&buffer, patch));
    const std::string text(buffer.ptr, buffer.size);
    git_buf_dispose(&buffer);
    const std::size_t begin = text.find("\n--- ") + 1;
    return text.substr(begin, text.find("\n@@ ", begin) + 1 - begin);
}

std::string
paint(std::string_view text, std::string_view color, DiffStyle style) {
    if (style == DiffStyle::PLAIN || color.empty()) {
        return std::string(text);
    }
    const std::size_t length =
        text.ends_with('\n') ? text.size() - 1 : text.size();
    return std::string(color)
        .append(text.substr(0, length))
        .append(kReset)
        .append(text.substr(length));
}

std::string_view line_color(char origin) {
    switch (origin) {
    case GIT_DIFF_LINE_ADDITION:
        return kGreen;
    case GIT_DIFF_LINE_DELETION:
        return kRed;
    default:
        return {};
    }
}

std::string render_line(const git_diff_line &line, DiffStyle style) {
    const bool has_prefix = line.origin == GIT_DIFF_LINE_CONTEXT ||
                            line.origin == GIT_DIFF_LINE_ADDITION ||
                            line.origin == GIT_DIFF_LINE_DELETION;
    std::string text(has_prefix ? 1 : 0, line.origin);
    text.append(line.content, line.content_len);
    return paint(text, line_color(line.origin), style);
}

std::optional<std::string> change_heading(
    const git_diff_line &line,
    const ConfigOutline &before,
    const ConfigOutline &after) {
    switch (line.origin) {
    case GIT_DIFF_LINE_DELETION:
        return before.heading(line.old_lineno - 1);
    case GIT_DIFF_LINE_ADDITION:
        return after.heading(line.new_lineno - 1);
    default:
        return std::nullopt;
    }
}

std::string render_hunk(
    git_patch *patch,
    std::size_t index,
    const ConfigOutline &before,
    const ConfigOutline &after,
    DiffStyle style) {
    const git_diff_hunk *hunk = nullptr;
    std::size_t line_count = 0;
    check(git_patch_get_hunk(&hunk, &line_count, patch, index));

    std::optional<std::string> heading;
    std::string body;
    for (std::size_t i = 0; i < line_count; ++i) {
        const git_diff_line *line = nullptr;
        check(git_patch_get_line_in_hunk(&line, patch, index, i));
        if (!heading) {
            heading = change_heading(*line, before, after);
        }
        body += render_line(*line, style);
    }

    const std::string header = std::data(hunk->header);
    std::string result =
        paint(header.substr(0, header.find(" @@") + 3), kCyan, style);
    if (heading && !heading->empty()) {
        result += " " + *heading;
    }
    return result + "\n" + body;
}
} // namespace

std::string render_config_diff(
    const std::string &path,
    const std::string &before,
    const std::string &after,
    DiffStyle style) {
    if (before == after) {
        return {};
    }

    const ConfigOutline before_outline(before);
    const ConfigOutline after_outline(after);
    const Patch patch = make_patch(path, before, after);

    std::string result;
    for (const auto &line : split_lines(file_header(patch.get()))) {
        result += paint(line, kBold, style) + "\n";
    }
    for (std::size_t i = 0; i < git_patch_num_hunks(patch.get()); ++i) {
        result +=
            render_hunk(patch.get(), i, before_outline, after_outline, style);
    }
    return result;
}
