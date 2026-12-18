#pragma once

#include <filesystem>
#include <optional>

#include "ocr_config.h"

class YamlConfigStore {
public:
    explicit YamlConfigStore(std::filesystem::path path);

    OcrConfig load() const;
    void save(const OcrConfig &config) const;

private:
    std::filesystem::path path_;
};

OcrConfig load_ocr_config(const std::filesystem::path &config_dir);
OcrProvidersConfig load_ocr_providers_config(const std::filesystem::path &config_dir);
void migrate_multimodal_protocol_config(const std::filesystem::path &config_dir, const std::string &legacy_name);

enum class OcrYamlPart { provider, credentials };

class OcrProviderYamlStore {
public:
    explicit OcrProviderYamlStore(std::filesystem::path directory);
    std::filesystem::path destination(OcrYamlPart part) const;
    std::string load(OcrProviderKind kind, const std::string &name, OcrYamlPart part) const;
    std::optional<std::string> load_default_provider(OcrProviderKind kind, const std::string &name) const;
    std::string clear_credentials(OcrProviderKind kind, const std::string &text) const;
    void save(OcrProviderKind kind, const std::string &name, OcrYamlPart part, const std::string &text) const;
    void reset_provider(OcrProviderKind kind, const std::string &name) const;

private:
    std::filesystem::path directory_;
};
