#pragma once

#include <charconv>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string_view>

inline std::uint16_t parse_port(std::string_view argument) {
    unsigned int port = 0;
    const auto end = argument.data() + argument.size();
    const auto result = std::from_chars(argument.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end || port == 0 ||
        port > (std::numeric_limits<std::uint16_t>::max)()) {
        throw std::invalid_argument("port must be an integer from 1 to 65535");
    }
    return static_cast<std::uint16_t>(port);
}
