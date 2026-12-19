#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct TranslationRequest;

struct TranslationBatchItem {
    std::string_view text;
    bool translate;
};

struct TranslationBatchRequest {
    std::vector<TranslationBatchItem> items;
    std::string_view target_language;
    std::string context;
};

class TranslationBackend {
public:
    virtual ~TranslationBackend() = default;
    virtual std::string translate(const TranslationRequest &request) const = 0;
    virtual std::vector<std::optional<std::string>> translate_batch(const TranslationBatchRequest &request) const = 0;
};
