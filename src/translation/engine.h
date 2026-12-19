#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct TranslationRequest {
    std::string text;
    std::string target_language;
    std::string context{};
};

class TranslationBackend;
class TranslationContext;
struct ModelApiConfig;
struct ModelApiProviderConfig;

enum class TranslationBatchMode { automatic, sequential, grouped };

struct TranslationRequestCounts {
    std::size_t groups = 0;
    std::size_t single_blocks = 0;
    std::size_t fallback_blocks = 0;
};

class TranslationEngine {
public:
    // Uses a running llama-server at 127.0.0.1 on the given port.
    static TranslationEngine local(std::uint16_t port, TranslationBatchMode mode = TranslationBatchMode::automatic);
    static TranslationEngine language_model(const ModelApiConfig &config, const ModelApiProviderConfig &provider,
                                            TranslationBatchMode mode = TranslationBatchMode::automatic);
    ~TranslationEngine();

    // Text, optional context, and the returned translation use UTF-8.
    std::string translate(const TranslationRequest &request) const;
    std::string translate(std::string_view text, std::string_view target_language) const;

    // Translates one region in reading order. Counts exclude supplemental requests within a single block.
    std::vector<std::string> translate_region(const TranslationContext &context, std::string_view target_language,
                                              TranslationRequestCounts *counts = nullptr) const;

private:
    TranslationEngine(std::unique_ptr<TranslationBackend> backend, std::size_t batch_budget) noexcept;

    std::unique_ptr<TranslationBackend> backend_;
    std::size_t batch_budget_;
};
