#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class LocalTranslator {
public:
    explicit LocalTranslator(std::uint16_t port) noexcept : port_(port) {}

    std::string translate(std::string_view text, std::string_view target_language) const;

private:
    std::uint16_t port_;
};
