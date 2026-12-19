#pragma once

#include "backend.h"
#include "net/model_api.h"

class ModelTranslationBackend final : public TranslationBackend {
public:
    ModelTranslationBackend(const ModelApiConfig &config, const ModelApiProviderConfig &provider);
    std::string translate(const TranslationRequest &request) const override;
    std::vector<std::optional<std::string>> translate_batch(const TranslationBatchRequest &request) const override;
    std::string payload_for(const TranslationRequest &request) const;
    static std::string response_text(ModelProtocol protocol, unsigned long status, std::string_view body);

    const net::ModelApi &api() const noexcept { return api_; }

private:
    net::ModelApi api_;
};
