#include "presentation/report.hpp"
#include "util/common.hpp"
#include <algorithm>
#include <cstddef>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/terminal.hpp>
#include <iostream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int FALLBACK_WIDTH = 80;
constexpr std::size_t COLUMN_SPACING = 2;

std::string convert_phase_to_string(RepoPhase phase) {
    switch (phase) {
    case RepoPhase::QUEUED:
        return "QUEUED";
    case RepoPhase::RUNNING:
        return "RUNNING";
    case RepoPhase::SUCCEEDED:
        return "SUCCEEDED";
    case RepoPhase::FAILED:
        return "FAILED";
    }
    return "UNKNOWN";
}

ftxui::Color convert_phase_to_color(RepoPhase phase) {
    switch (phase) {
    case RepoPhase::QUEUED:
        return ftxui::Color::GrayLight;
    case RepoPhase::RUNNING:
        return ftxui::Color::Yellow;
    case RepoPhase::SUCCEEDED:
        return ftxui::Color::Green;
    case RepoPhase::FAILED:
        return ftxui::Color::Red;
    }
    return ftxui::Color::White;
}

ftxui::Color convert_level_to_color(MessageLevel level) {
    switch (level) {
    case MessageLevel::INFO:
        return ftxui::Color::GrayLight;
    case MessageLevel::WARNING:
        return ftxui::Color::Yellow;
    case MessageLevel::ERROR:
        return ftxui::Color::Red;
    case MessageLevel::OUTPUT:
        return ftxui::Color::White;
    }
    return ftxui::Color::White;
}

LineList add_title(const std::string &name, OutputMode mode, LineList body) {
    std::vector<Line> title{
        {
            .kind = LineKind::TITLE,
            .cells = {{.text = "mrm"}, {.text = name}},
            .style = {.bold = true},
        },
    };
    if (mode == OutputMode::TUI) {
        title.push_back({.kind = LineKind::RULE, .cells = {}});
    }
    const std::size_t count = title.size() + body.count;
    return {
        .count = count,
        .line =
            [title = std::move(title),
             body = std::move(body)](std::size_t index) {
                return index < title.size() ? title[index]
                                            : body.line(index - title.size());
            },
    };
}

struct ProgressSection {
    std::size_t start;
    const TreeRun *tree;
    const RepoRun *repo;
};

Line build_section_line(const ProgressSection &section, std::size_t offset) {
    if (section.tree == nullptr) {
        return {.cells = {{.text = ""}}};
    }
    if (section.repo == nullptr) {
        return {
            .cells = {{.text = section.tree->root}},
            .style = {.bold = true},
        };
    }
    if (offset == 0) {
        return build_run_heading(
            section.repo->phase,
            section.tree->root,
            section.repo->name);
    }
    const Message &message = section.repo->messages[offset - 1];
    return {
        .kind = LineKind::MESSAGE,
        .cells = {{.text = message.text}},
        .style = {.color = convert_level_to_color(message.level)},
    };
}

struct Column {
    std::string title;
    ftxui::Color color = ftxui::Color::Default;
    bool align_right = false;
    std::size_t width = title.length();
};

using Row = std::vector<std::string>;

std::string pad(const std::string &text, const Column &column) {
    const std::string padding(
        column.width - std::min(column.width, text.length()),
        ' ');
    return column.align_right ? padding + text : text + padding;
}

Line build_bold_row(
    const std::vector<Column> &columns,
    const Row &row,
    ftxui::Color color = ftxui::Color::Default) {
    Line line{.cells = {}, .style = {.color = color}};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        line.cells.push_back(
            {.text = pad(row[i], columns[i]), .style = {.bold = true}});
    }
    return line;
}

Line build_row(const std::vector<Column> &columns, const Row &row) {
    Line line;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        line.cells.push_back({
            .text = pad(row[i], columns[i]),
            .style = {.color = columns[i].color},
        });
    }
    return line;
}

Line build_dashes(const std::vector<Column> &columns) {
    std::size_t width = COLUMN_SPACING * (columns.size() - 1);
    for (const auto &column : columns) {
        width += column.width;
    }
    return {.cells = {{.text = std::string(width, '-')}}};
}

std::vector<Line> build_table(
    std::vector<Column> columns,
    const std::vector<Row> &rows,
    const Row &total = {}) {
    Row header;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        header.push_back(columns[i].title);
        for (const auto &row : rows) {
            columns[i].width = std::max(columns[i].width, row[i].length());
        }
    }
    std::vector<Line> lines{
        build_bold_row(columns, header, ftxui::Color::White),
        build_dashes(columns),
    };
    for (const auto &row : rows) {
        lines.push_back(build_row(columns, row));
    }
    if (!total.empty()) {
        lines.push_back(build_dashes(columns));
        lines.push_back(build_bold_row(columns, total));
    }
    return lines;
}

Column build_root_column(const std::vector<Tree> &trees) {
    Column column{.title = "ROOT", .color = ftxui::Color::Cyan};
    for (const auto &tree : trees) {
        column.width = std::max(column.width, tree.root.length());
    }
    return column;
}

std::vector<Line> build_repo_table(const std::vector<Tree> &trees) {
    std::vector<Row> rows;
    for (const auto &tree : trees) {
        for (const auto &repo : tree.repos) {
            const Branch *current = find_current_branch(repo.branches);
            rows.push_back({
                tree.root,
                repo.name,
                std::to_string(repo.remotes.size()),
                std::to_string(repo.branches.size()),
                current == nullptr ? "" : current->name,
            });
        }
    }
    return build_table(
        {
            build_root_column(trees),
            {.title = "NAME"},
            {.title = "REMOTES", .align_right = true},
            {.title = "BRANCHES", .align_right = true},
            {.title = "CURRENT", .color = ftxui::Color::Yellow},
        },
        rows);
}

std::vector<Line> build_summary_table(const std::vector<Tree> &trees) {
    std::vector<Row> rows;
    std::size_t total = 0;
    for (const auto &tree : trees) {
        rows.push_back({tree.root, std::to_string(tree.repos.size())});
        total += tree.repos.size();
    }
    return build_table(
        {build_root_column(trees), {.title = "REPOS", .align_right = true}},
        rows,
        {"TOTAL", std::to_string(total)});
}

LineList build_list(const std::vector<Tree> &trees, ListFormat format) {
    auto lines = format == ListFormat::SUMMARY ? build_summary_table(trees)
                                               : build_repo_table(trees);
    const std::size_t count = lines.size();
    return {
        .count = count,
        .line = [lines = std::move(lines)](
                    std::size_t index) { return lines[index]; },
    };
}

} // namespace

Line build_run_heading(
    RepoPhase phase,
    const std::string &root,
    const std::string &repo) {
    return {
        .kind = LineKind::HEADING,
        .cells =
            {
                {
                    .text = convert_phase_to_string(phase),
                    .style = {.color = convert_phase_to_color(phase)},
                },
                {.text = construct_repo_path(root, repo)},
            },
    };
}

LineList
build_progress_report(const std::vector<TreeRun> &runs, OutputMode mode) {
    const bool blank_line_first = mode == OutputMode::TEXT;
    std::vector<ProgressSection> sections;
    std::size_t count = 0;
    const auto add_section =
        [&](const TreeRun *tree, const RepoRun *repo, std::size_t lines) {
            sections.push_back({.start = count, .tree = tree, .repo = repo});
            count += lines;
        };
    for (const auto &tree : runs) {
        if (blank_line_first) {
            add_section(nullptr, nullptr, 1);
        }
        add_section(&tree, nullptr, 1);
        for (const auto &repo : tree.repos) {
            add_section(&tree, &repo, 1 + repo.messages.size());
        }
        if (!blank_line_first) {
            add_section(nullptr, nullptr, 1);
        }
    }
    return add_title(
        mode == OutputMode::TUI ? "live status" : "report",
        mode,
        {
            .count = count,
            .line =
                [sections = std::move(sections)](std::size_t index) {
                    const auto section = std::prev(
                        std::ranges::upper_bound(
                            sections,
                            index,
                            {},
                            &ProgressSection::start));
                    return build_section_line(*section, index - section->start);
                },
        });
}

void print_report(const LineList &report, OutputMode mode) {
    if (mode == OutputMode::TEXT) {
        print_plain(report, std::cout);
        return;
    }
    const int width = ftxui::Terminal::Size().dimx;
    print_styled(report, width > 0 ? width : FALLBACK_WIDTH, std::cout);
}

void print_quiet_progress(const std::vector<TreeRun> &runs) {
    const auto for_each_message = [&](const auto &visit) {
        for (const auto &tree : runs) {
            for (const auto &repo : tree.repos) {
                for (const auto &message : repo.messages) {
                    visit(tree, repo, message);
                }
            }
        }
    };
    for_each_message(
        [](const TreeRun &, const RepoRun &, const Message &message) {
            if (message.level == MessageLevel::OUTPUT) {
                std::cout << message.text << '\n';
            }
        });
    std::cout.flush();
    for_each_message(
        [](const TreeRun &tree, const RepoRun &repo, const Message &message) {
            if (message.level == MessageLevel::WARNING ||
                message.level == MessageLevel::ERROR) {
                std::cerr << construct_repo_path(tree.root, repo.name) + ": " +
                                 message.text + "\n";
            }
        });
}

void print_list_report(
    const std::vector<Tree> &trees,
    ListFormat format,
    OutputMode mode,
    OutputStyle style) {
    auto list = build_list(trees, format);
    if (style == OutputStyle::QUIET) {
        print_report(list, OutputMode::TEXT);
        return;
    }
    const bool summary_title =
        mode == OutputMode::TUI && format == ListFormat::SUMMARY;
    print_report(
        add_title(
            summary_title ? "list summary" : "list",
            mode,
            std::move(list)),
        mode);
}
