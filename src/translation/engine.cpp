#include "engine.h"

#include "local_backend.h"
#include "model_backend.h"
#include "tencent_backend.h"

#include <stdexcept>
#include <utility>

TranslationEngine::TranslationEngine(std::unique_ptr<TranslationBackend> backend) noexcept
    : backend_(std::move(backend)) {}

TranslationEngine::~TranslationEngine() = default;

TranslationEngine TranslationEngine::local(std::uint16_t port) {
    if (port == 0) {
        throw std::invalid_argument("llama-server port must be nonzero");
    }
    return TranslationEngine(std::make_unique<LocalTranslationBackend>(port));
}

TranslationEngine TranslationEngine::tencent_cloud(const TencentTranslationConfig &config,
                                                    const TencentTranslationProviderConfig &provider) {
    return TranslationEngine(std::make_unique<TencentTranslationBackend>(config, provider));
}

TranslationEngine TranslationEngine::language_model(const ModelApiConfig &config, const ModelApiProviderConfig &provider) {
    return TranslationEngine(std::make_unique<ModelTranslationBackend>(config, provider));
}

std::string TranslationEngine::translate(const TranslationRequest &request) const {
    if (request.text.find_first_not_of(" \t\r\n") == std::string::npos ||
        request.target_language.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("text and target language must not be blank");
    }
    return backend_->translate(request);
}

std::string TranslationEngine::translate(std::string_view text, std::string_view target_language) const {
    return translate({std::string(text), std::string(target_language)});
}
