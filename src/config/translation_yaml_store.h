#pragma once

#include "model_api_config.h"

#include "translation/tencent_backend.h"

#include <filesystem>
#include <map>

enum class TranslationYamlPart { provider, credentials };
enum class TranslationProviderKind { cloud_service, language_model };

class TranslationYamlStore {
public:
    explicit TranslationYamlStore(std::filesystem::path directory);
    std::map<std::string, std::string> providers() const;
    TencentTranslationConfig credentials(const std::string &name) const;
    TencentTranslationProviderConfig provider(const std::string &name) const;
    ModelApiConfig model_credentials(const std::string &name) const;
    ModelApiProviderConfig model_provider(const std::string &name) const;
    std::filesystem::path destination(TranslationYamlPart part) const;
    std::string load(const std::string &name, TranslationYamlPart part,
                     TranslationProviderKind kind = TranslationProviderKind::cloud_service) const;
    std::string default_provider(const std::string &name,
                                 TranslationProviderKind kind = TranslationProviderKind::cloud_service) const;
    void save(const std::string &name, TranslationYamlPart part, const std::string &text,
              TranslationProviderKind kind = TranslationProviderKind::cloud_service) const;
    void reset_provider(const std::string &name,
                        TranslationProviderKind kind = TranslationProviderKind::cloud_service) const;

private:
    std::filesystem::path default_path(TranslationYamlPart part) const;
    std::filesystem::path directory_;
};
