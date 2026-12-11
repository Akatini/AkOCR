#include "yaml_config_store.h"

#include <fstream>
#include <random>
#include <stdexcept>
#include <utility>

#include <yaml-cpp/yaml.h>

namespace {

YAML::Node load_config_map(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open OCR configuration: " + path.u8string());
    }
    const auto root = YAML::Load(file);
    if (!root.IsMap()) {
        throw std::runtime_error("expected an OCR configuration mapping in " + path.u8string());
    }
    return root;
}

YAML::Node config_section(const YAML::Node &root, const char *name, const std::filesystem::path &path) {
    const auto section = root[name];
    if (section && !section.IsMap()) {
        throw std::runtime_error("expected a " + std::string(name) + " mapping in " + path.u8string());
    }
    return section;
}

std::runtime_error invalid_yaml(const std::filesystem::path &path, const YAML::Exception &error) {
    auto message = "invalid OCR configuration: " + path.u8string();
    if (!error.mark.is_null()) {
        message += " (line " + std::to_string(error.mark.line + 1) + ")";
    }
    return std::runtime_error(message);
}

std::string require_field(const YAML::Node &section, const std::string &section_name, const char *name,
                          const std::filesystem::path &path) {
    const auto field = section[name];
    if (!field || !field.IsScalar() || field.Scalar().empty()) {
        throw std::runtime_error("expected a value for " + section_name + "." + name +
                                 " in " + path.u8string());
    }
    return field.Scalar();
}

template<typename T>
void read_optional_field(const YAML::Node &section, const char *name, T &value) {
    if (const auto field = section[name]) {
        value = field.as<T>();
    }
}

template<typename T>
void read_optional_field(const YAML::Node &section, const char *name, std::optional<T> &value) {
    if (const auto field = section[name]) {
        value = field.as<T>();
    }
}

struct ConfigCategory {
    const char *key;
    const char *legacy_instance;
};

constexpr ConfigCategory ocr_services{"ocr_services", "tencent"};
constexpr ConfigCategory multimodal{"multimodal", "deepseek"};

const char *legacy_multimodal_section(const YAML::Node &root) {
    return root["multimodal_ocr"] ? "multimodal_ocr" : "deepseek_ocr";
}

template<typename Config, typename Parse>
void read_instances(const YAML::Node &root, const ConfigCategory &category, const char *legacy_section,
                    const std::filesystem::path &path, std::map<std::string, Config> &instances, Parse parse) {
    if (const auto group = config_section(root, category.key, path)) {
        for (const auto &entry : group) {
            const auto name = entry.first.as<std::string>();
            const auto key = std::string(category.key) + "." + name;
            if (name.empty() || !entry.second.IsMap()) {
                throw std::runtime_error("expected a named instance mapping at " + key + " in " + path.u8string());
            }
            if (instances.count(name) != 0) {
                throw std::runtime_error("duplicate OCR instance " + key + " in " + path.u8string());
            }
            instances.emplace(name, parse(entry.second, key, false));
        }
    } else if (const auto legacy = config_section(root, legacy_section, path)) {
        instances.emplace(category.legacy_instance, parse(legacy, legacy_section, true));
    }
}

void validate_timeout(int timeout, const std::string &instance) {
    if (timeout <= 0) {
        throw std::invalid_argument(instance + ".timeout_seconds must be positive");
    }
}

TencentOcrConfig parse_tencent_settings(const YAML::Node &node, const std::string &instance, bool) {
    TencentOcrConfig settings;
    read_optional_field(node, "secret_id", settings.secret_id);
    read_optional_field(node, "secret_key", settings.secret_key);
    read_optional_field(node, "region", settings.region);
    read_optional_field(node, "timeout_seconds", settings.timeout_seconds);
    validate_timeout(settings.timeout_seconds, instance);
    return settings;
}

MultimodalOcrConfig parse_multimodal_settings(const YAML::Node &node, const std::string &instance, bool) {
    MultimodalOcrConfig settings;
    read_optional_field(node, "api_key", settings.api_key);
    read_optional_field(node, "timeout_seconds", settings.timeout_seconds);
    validate_timeout(settings.timeout_seconds, instance);
    return settings;
}

TencentOcrProviderConfig parse_tencent_provider(const YAML::Node &node, const std::string &key,
                                               const std::filesystem::path &path) {
    return {
        require_field(node, key, "host", path),
        require_field(node, key, "action", path),
        require_field(node, key, "api_version", path)
    };
}

MultimodalOcrProviderConfig parse_chat_completions_provider(const YAML::Node &node, const std::string &key,
                                                         const std::filesystem::path &path) {
    MultimodalOcrProviderConfig settings;
    settings.base_url = require_field(node, key, "base_url", path);
    settings.model = require_field(node, key, "model", path);
    if (key == "deepseek_ocr") {
        settings.temperature = 0;
        settings.max_tokens = 8192;
        settings.thinking = false;
    }
    read_optional_field(node, "temperature", settings.temperature);
    read_optional_field(node, "max_tokens", settings.max_tokens);
    read_optional_field(node, "thinking", settings.thinking);
    return settings;
}

template<typename Config>
using ProviderParser = Config (*)(const YAML::Node &, const std::string &, const std::filesystem::path &);

const std::map<std::string, ProviderParser<TencentOcrProviderConfig>> ocr_service_protocols{
    {"tencent_ocr", parse_tencent_provider}
};
const std::map<std::string, ProviderParser<MultimodalOcrProviderConfig>> multimodal_protocols{
    {"chat_completions", parse_chat_completions_provider}
};

template<typename Config>
void read_providers(const YAML::Node &root, const ConfigCategory &category, const char *legacy_section,
                    const char *legacy_protocol, const std::filesystem::path &path,
                    const std::map<std::string, ProviderParser<Config>> &parsers,
                    std::map<std::string, Config> &instances) {
    read_instances(root, category, legacy_section, path, instances,
                   [&](const YAML::Node &node, const std::string &key, bool legacy) {
        const auto protocol = legacy ? legacy_protocol : require_field(node, key, "protocol", path);
        const auto parser = parsers.find(protocol);
        if (parser == parsers.end()) {
            throw std::runtime_error("unsupported protocol for " + key + " in " + path.u8string());
        }
        return parser->second(node, key, path);
    });
}

void write_settings(YAML::Emitter &yaml, const TencentOcrConfig &settings) {
    yaml << YAML::Key << "secret_id" << YAML::Value << YAML::DoubleQuoted << settings.secret_id
         << YAML::Key << "secret_key" << YAML::Value << YAML::DoubleQuoted << settings.secret_key
         << YAML::Key << "region" << YAML::Value << YAML::DoubleQuoted << settings.region;
}

void write_settings(YAML::Emitter &yaml, const MultimodalOcrConfig &settings) {
    yaml << YAML::Key << "api_key" << YAML::Value << YAML::DoubleQuoted << settings.api_key;
}

template<typename Config>
void write_instances(YAML::Emitter &yaml, const char *category, const std::map<std::string, Config> &instances) {
    yaml << YAML::Key << category << YAML::Value << YAML::BeginMap;
    for (const auto &[name, settings] : instances) {
        if (name.empty()) {
            throw std::invalid_argument("expected a named OCR instance in " + std::string(category));
        }
        validate_timeout(settings.timeout_seconds, std::string(category) + "." + name);
        yaml << YAML::Key << name << YAML::Value << YAML::BeginMap;
        write_settings(yaml, settings);
        yaml << YAML::Key << "timeout_seconds" << YAML::Value << settings.timeout_seconds << YAML::EndMap;
    }
    yaml << YAML::EndMap;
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
    OcrConfig config;
    try {
        const auto root = load_config_map(path_);
        read_instances(root, ocr_services, "tencent_ocr", path_, config.ocr_services, parse_tencent_settings);
        read_instances(root, multimodal, legacy_multimodal_section(root), path_, config.multimodal,
                       parse_multimodal_settings);
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path_, error);
    }
    return config;
}

OcrConfig load_ocr_config(const std::filesystem::path &config_dir) {
    const auto dev_path = config_dir / "ocr.dev.yaml";
    return YamlConfigStore(std::filesystem::exists(dev_path) ? dev_path : config_dir / "ocr.yaml").load();
}

OcrProvidersConfig load_ocr_providers_config(const std::filesystem::path &config_dir) {
    const auto path = config_dir / "ocr.providers.yaml";
    OcrProvidersConfig config;
    try {
        const auto root = load_config_map(path);
        read_providers(root, ocr_services, "tencent_ocr", "tencent_ocr", path,
                       ocr_service_protocols, config.ocr_services);
        read_providers(root, multimodal, legacy_multimodal_section(root), "chat_completions", path,
                       multimodal_protocols, config.multimodal);
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
    return config;
}

void YamlConfigStore::save(const OcrConfig &config) const {
    YAML::Emitter yaml;
    yaml << YAML::BeginMap;
    write_instances(yaml, ocr_services.key, config.ocr_services);
    write_instances(yaml, multimodal.key, config.multimodal);
    yaml << YAML::EndMap;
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
