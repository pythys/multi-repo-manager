#ifndef SRC_LIB_PRESENTATION_REPORT_HPP_
#define SRC_LIB_PRESENTATION_REPORT_HPP_

#include "core/run_state.hpp"
#include "core/tree.hpp"
#include "presentation/line_list.hpp"
#include "util/runtime.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class ListFormat : std::uint8_t { TABLE, SUMMARY };

Line build_run_heading(
    RepoPhase phase,
    const std::string &root,
    const std::string &repo);

LineList
build_progress_report(const std::vector<TreeRun> &runs, OutputMode mode);

void print_report(const LineList &report, OutputMode mode);

void print_quiet_progress(const std::vector<TreeRun> &runs);

void print_list_report(
    const std::vector<Tree> &trees,
    ListFormat format,
    OutputMode mode,
    OutputStyle style);

#endif // SRC_LIB_PRESENTATION_REPORT_HPP_
