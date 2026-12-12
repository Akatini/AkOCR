#pragma once

#include <string>

struct TranslationRequest;

class TranslationBackend {
public:
    virtual ~TranslationBackend() = default;
    virtual std::string translate(const TranslationRequest &request) const = 0;
};
