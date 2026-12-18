#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

struct TranslationRequest {
    std::string text;
    std::string target_language;
    std::string context{};
};

class TranslationBackend;
struct TencentTranslationConfig;
struct TencentTranslationProviderConfig;
struct ModelApiConfig;
struct ModelApiProviderConfig;

class TranslationEngine {
public:
    // Uses a running llama-server at 127.0.0.1 on the given port.
    static TranslationEngine local(std::uint16_t port);
    static TranslationEngine tencent_cloud(const TencentTranslationConfig &config,
                                           const TencentTranslationProviderConfig &provider);
    static TranslationEngine language_model(const ModelApiConfig &config, const ModelApiProviderConfig &provider);
    ~TranslationEngine();

    // Text, optional context, and the returned translation use UTF-8.
    std::string translate(const TranslationRequest &request) const;
    std::string translate(std::string_view text, std::string_view target_language) const;

private:
    explicit TranslationEngine(std::unique_ptr<TranslationBackend> backend) noexcept;

    std::unique_ptr<TranslationBackend> backend_;
};
