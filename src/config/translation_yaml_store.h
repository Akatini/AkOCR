#pragma once

#include "model_api_config.h"

#include <filesystem>

enum class TranslationYamlPart { provider, credentials };

class TranslationYamlStore {
public:
    explicit TranslationYamlStore(std::filesystem::path directory);
    ModelApiConfig model_credentials(const std::string &name) const;
    ModelApiProviderConfig model_provider(const std::string &name) const;
    std::filesystem::path destination(TranslationYamlPart part) const;
    std::string load(const std::string &name, TranslationYamlPart part) const;
    std::string default_provider(const std::string &name) const;
    std::string clear_credentials(const std::string &text) const;
    void save(const std::string &name, TranslationYamlPart part, const std::string &text) const;
    void reset_provider(const std::string &name) const;

private:
    std::filesystem::path default_path(TranslationYamlPart part) const;
    std::filesystem::path directory_;
};
