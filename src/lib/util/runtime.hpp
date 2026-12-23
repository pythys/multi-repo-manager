#ifndef SRC_LIB_UTIL_RUNTIME_HPP_
#define SRC_LIB_UTIL_RUNTIME_HPP_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

enum class OutputMode : std::uint8_t { TUI, TEXT };
enum class OutputStyle : std::uint8_t { FULL, QUIET };

std::optional<std::string> get_env(const char *name);
std::optional<std::filesystem::path> get_home_directory();

OutputMode detect_output_mode();

bool color_allowed(
    bool is_terminal,
    const std::optional<std::string> &no_color,
    const std::optional<std::string> &term);

bool stdout_supports_color();

#endif // SRC_LIB_UTIL_RUNTIME_HPP_
