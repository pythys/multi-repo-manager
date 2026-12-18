#ifndef SRC_LIB_PRESENTATION_CONFIG_DIFF_HPP_
#define SRC_LIB_PRESENTATION_CONFIG_DIFF_HPP_

#include <cstdint>
#include <string>

enum class DiffStyle : std::uint8_t { PLAIN, COLOR };

std::string render_config_diff(
    const std::string &path,
    const std::string &before,
    const std::string &after,
    DiffStyle style);

#endif // SRC_LIB_PRESENTATION_CONFIG_DIFF_HPP_
