#pragma once

#include <filesystem>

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
