#pragma once

#include <cstdint>
#include <string>
#include <string_view>

struct TranslationRequest {
    std::string text;
    std::string target_language;
    std::string context{};
};

class LocalTranslator {
public:
    explicit LocalTranslator(std::uint16_t port) noexcept : port_(port) {}

    std::string translate(std::string_view text, std::string_view target_language) const;
    std::string translate(const TranslationRequest &request) const;

private:
    std::uint16_t port_;
};
