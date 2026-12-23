#ifndef SRC_LIB_PRESENTATION_LINE_LIST_HPP_
#define SRC_LIB_PRESENTATION_LINE_LIST_HPP_

#include <cstddef>
#include <cstdint>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>
#include <ftxui/screen/color.hpp>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

struct TextStyle {
    ftxui::Color color = ftxui::Color::Default;
    bool bold = false;
};

struct Cell {
    std::string text;
    TextStyle style = {};
};

enum class LineKind : std::uint8_t { ROW, TITLE, RULE, HEADING, MESSAGE };

struct Line {
    LineKind kind = LineKind::ROW;
    std::vector<Cell> cells;
    TextStyle style = {};
};

struct LineList {
    std::size_t count = 0;
    std::function<Line(std::size_t)> line;
};

std::string format_plain(const Line &line);

ftxui::Element scroll_lines(LineList list, std::size_t focused);

void print_styled(const LineList &list, int width, std::ostream &stream);

void print_plain(const LineList &list, std::ostream &stream);

#endif // SRC_LIB_PRESENTATION_LINE_LIST_HPP_
