#pragma once

#include <cstdint>

#include "backend.h"

class LocalTranslationBackend final : public TranslationBackend {
public:
    explicit LocalTranslationBackend(std::uint16_t port) noexcept : port_(port) {}

    std::string translate(const TranslationRequest &request) const override;

private:
    std::uint16_t port_;
};
