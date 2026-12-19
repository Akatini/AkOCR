#pragma once

#include <cstdint>
#include <string_view>

#include "backend.h"

class LocalTranslationBackend final : public TranslationBackend {
public:
    explicit LocalTranslationBackend(std::uint16_t port) noexcept : port_(port) {}

    std::string translate(const TranslationRequest &request) const override;
    std::vector<std::optional<std::string>> translate_batch(const TranslationBatchRequest &request) const override;
    static std::string completion_payload(const TranslationRequest &request);
    static std::string completion_text(std::string_view body);

private:
    std::uint16_t port_;
};
