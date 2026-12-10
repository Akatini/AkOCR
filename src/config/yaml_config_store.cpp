#include "yaml_config_store.h"

#include <fstream>
#include <random>
#include <stdexcept>
#include <utility>

#include <yaml-cpp/yaml.h>

namespace {

void validate(const OcrConfig &config) {
    if (config.tencent_ocr.timeout_seconds <= 0) {
        throw std::invalid_argument("tencent_ocr.timeout_seconds must be positive");
    }
}

// 在配置文件所在目录准备独立的临时文件，写完后再原子替换。
class ConfigStagingDirectory {
public:
    explicit ConfigStagingDirectory(const std::filesystem::path &directory) {
        std::random_device random;
        for (int attempt = 0; attempt < 8; ++attempt) {
            auto candidate = directory / (".ocr-config-" + std::to_string(random()));
            auto temporary = candidate / "config.yaml";
            if (std::filesystem::create_directory(candidate)) {
                path_ = std::move(candidate);
                file_ = std::move(temporary);
                return;
            }
        }
        throw std::runtime_error("cannot create a temporary OCR configuration directory");
    }

    ~ConfigStagingDirectory() {
        std::error_code error;
        std::filesystem::remove(file_, error);
        std::filesystem::remove(path_, error);
    }

    const std::filesystem::path &file() const noexcept { return file_; }

private:
    std::filesystem::path path_;
    std::filesystem::path file_;
};

} // namespace

YamlConfigStore::YamlConfigStore(std::filesystem::path path) : path_(std::move(path)) {}

OcrConfig YamlConfigStore::load() const {
    std::ifstream file(path_, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open OCR configuration: " + path_.u8string());
    }

    OcrConfig config;
    try {
        const auto root = YAML::Load(file);
        if (!root.IsMap() || !root["tencent_ocr"].IsMap()) {
            throw std::runtime_error("expected a tencent_ocr mapping in " + path_.u8string());
        }
        const auto tencent = root["tencent_ocr"];
        if (const auto id = tencent["secret_id"]) {
            config.tencent_ocr.secret_id = id.as<std::string>();
        }
        if (const auto key = tencent["secret_key"]) {
            config.tencent_ocr.secret_key = key.as<std::string>();
        }
        if (const auto region = tencent["region"]) {
            config.tencent_ocr.region = region.as<std::string>();
        }
        if (const auto timeout = tencent["timeout_seconds"]) {
            config.tencent_ocr.timeout_seconds = timeout.as<int>();
        }
    } catch (const YAML::Exception &error) {
        throw std::runtime_error("invalid OCR configuration: " + path_.u8string() +
                                 " (line " + std::to_string(error.mark.line + 1) + ")");
    }
    validate(config);
    return config;
}

void YamlConfigStore::save(const OcrConfig &config) const {
    validate(config);
    const auto &tencent = config.tencent_ocr;
    YAML::Emitter yaml;
    yaml << YAML::BeginMap << YAML::Key << "tencent_ocr" << YAML::Value << YAML::BeginMap
         << YAML::Key << "secret_id" << YAML::Value << YAML::DoubleQuoted << tencent.secret_id
         << YAML::Key << "secret_key" << YAML::Value << YAML::DoubleQuoted << tencent.secret_key
         << YAML::Key << "region" << YAML::Value << YAML::DoubleQuoted << tencent.region
         << YAML::Key << "timeout_seconds" << YAML::Value << tencent.timeout_seconds
         << YAML::EndMap << YAML::EndMap;
    if (!yaml.good()) {
        throw std::runtime_error("cannot serialize OCR configuration");
    }

    const auto directory = path_.parent_path();
    if (!directory.empty()) {
        std::filesystem::create_directories(directory);
    }
    const ConfigStagingDirectory staging(directory);
    const auto &temporary = staging.file();
    std::ofstream file(temporary, std::ios::binary);
    file << yaml.c_str() << '\n';
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write OCR configuration: " + path_.u8string());
    }
    std::filesystem::rename(temporary, path_);
}
