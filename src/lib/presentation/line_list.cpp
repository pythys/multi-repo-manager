#include "presentation/line_list.hpp"
#include <algorithm>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>
#include <memory>
#include <ostream>
#include <string>
#include <utility>

namespace {
constexpr std::size_t PRINTED_LINES_PER_SCREEN = 1000;
constexpr const char *COLUMN_GAP = "  ";

ftxui::Element apply_style(ftxui::Element element, const TextStyle &style) {
    if (style.bold) {
        element = ftxui::bold(std::move(element));
    }
    if (style.color != ftxui::Color(ftxui::Color::Default)) {
        element = ftxui::color(style.color, std::move(element));
    }
    return element;
}

ftxui::Element build_gap(LineKind kind) {
    return kind == LineKind::ROW ? ftxui::text(COLUMN_GAP) : ftxui::separator();
}

std::string join_cells(const Line &line, const std::string &gap) {
    std::string text;
    for (const auto &cell : line.cells) {
        text += (&cell == &line.cells.front() ? "" : gap) + cell.text;
    }
    return text;
}

ftxui::Element build_element(const Line &line) {
    if (line.kind == LineKind::RULE) {
        return ftxui::separator();
    }
    if (line.kind == LineKind::MESSAGE) {
        return apply_style(
            ftxui::text("  " + join_cells(line, "")),
            line.style);
    }
    ftxui::Elements parts;
    for (const auto &cell : line.cells) {
        if (&cell != &line.cells.front()) {
            parts.push_back(build_gap(line.kind));
        }
        parts.push_back(apply_style(ftxui::text(cell.text), cell.style));
    }
    return apply_style(ftxui::hbox(std::move(parts)), line.style);
}

class VisibleLines final : public ftxui::Node {
  public:
    VisibleLines(
        LineList list,
        std::size_t focused,
        std::shared_ptr<const ftxui::Box> viewport)
        : list_(std::move(list)), focused_(focused),
          viewport_(std::move(viewport)) {}

    void ComputeRequirement() override {
        requirement_ = {};
        if (focused_ < list_.count) {
            focused_line_ = build_element(list_.line(focused_)) | ftxui::focus;
            focused_line_->ComputeRequirement();
            requirement_ = focused_line_->requirement();
            requirement_.focused.box.Shift(0, static_cast<int>(focused_));
        }
        requirement_.min_y = static_cast<int>(list_.count);
    }

    void SetBox(ftxui::Box box) override {
        Node::SetBox(box);
        const int first = std::max(box.y_min, viewport_->y_min);
        const int last = std::min(
            viewport_->y_max,
            box.y_min + static_cast<int>(list_.count) - 1);
        ftxui::Elements lines;
        for (int y = first; y <= last; ++y) {
            const auto index = static_cast<std::size_t>(y - box.y_min);
            lines.push_back(
                index == focused_ ? focused_line_
                                  : build_element(list_.line(index)));
        }
        auto visible = ftxui::vbox(std::move(lines));
        visible->ComputeRequirement();
        visible->SetBox({
            .x_min = box.x_min,
            .x_max = box.x_max,
            .y_min = first,
            .y_max = last,
        });
        children_ = {std::move(visible)};
    }

  private:
    LineList list_;
    std::size_t focused_;
    std::shared_ptr<const ftxui::Box> viewport_;
    ftxui::Element focused_line_;
};

class Viewport final : public ftxui::Node {
  public:
    Viewport(ftxui::Element child, std::shared_ptr<ftxui::Box> box)
        : Node({std::move(child)}), viewport_(std::move(box)) {}

    void SetBox(ftxui::Box box) override {
        Node::SetBox(box);
        *viewport_ = box;
        children_[0]->SetBox(box);
    }

  private:
    std::shared_ptr<ftxui::Box> viewport_;
};
} // namespace

std::string format_plain(const Line &line) {
    switch (line.kind) {
    case LineKind::ROW:
        return join_cells(line, COLUMN_GAP);
    case LineKind::TITLE:
        return join_cells(line, " ");
    case LineKind::HEADING:
        return "[" + join_cells(line, "] ");
    case LineKind::MESSAGE:
        return "  - " + join_cells(line, "");
    case LineKind::RULE:
        return "";
    }
    return "";
}

ftxui::Element scroll_lines(LineList list, std::size_t focused) {
    auto viewport = std::make_shared<ftxui::Box>();
    auto lines =
        std::make_shared<VisibleLines>(std::move(list), focused, viewport);
    return std::make_shared<Viewport>(
        ftxui::vscroll_indicator(std::move(lines)) | ftxui::frame,
        std::move(viewport));
}

void print_styled(const LineList &list, int width, std::ostream &stream) {
    for (std::size_t first = 0; first < list.count;
         first += PRINTED_LINES_PER_SCREEN) {
        const std::size_t last =
            std::min(list.count, first + PRINTED_LINES_PER_SCREEN);
        ftxui::Elements lines;
        for (std::size_t i = first; i < last; ++i) {
            lines.push_back(build_element(list.line(i)));
        }
        auto screen = ftxui::Screen::Create(
            ftxui::Dimension::Fixed(width),
            ftxui::Dimension::Fixed(static_cast<int>(last - first)));
        ftxui::Render(screen, ftxui::vbox(std::move(lines)));
        stream << screen.ToString() << "\r\n";
    }
    stream.flush();
}

void print_plain(const LineList &list, std::ostream &stream) {
    for (std::size_t i = 0; i < list.count; ++i) {
        stream << format_plain(list.line(i)) << '\n';
    }
    stream.flush();
}
