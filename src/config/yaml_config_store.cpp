#include "yaml_config_store.h"
#include "translation_yaml_store.h"

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <yaml-cpp/yaml.h>

#include "net/https.h"

namespace {

YAML::Node load_config_map(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open configuration: " + path.u8string());
    }
    const auto root = YAML::Load(file);
    if (!root.IsMap()) {
        throw std::runtime_error("expected a configuration mapping in " + path.u8string());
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
    auto message = "invalid configuration: " + path.u8string();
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
    }
    if (instances.count(category.legacy_instance) == 0) {
        if (const auto legacy = config_section(root, legacy_section, path)) {
            instances.emplace(category.legacy_instance, parse(legacy, legacy_section, true));
        }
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
    read_optional_field(node, "migrated_key_base_url", settings.migrated_key_base_url);
    validate_timeout(settings.timeout_seconds, instance);
    return settings;
}

TencentOcrProviderConfig parse_tencent_provider(const YAML::Node &node, const std::string &key,
                                               const std::filesystem::path &path) {
    TencentOcrProviderConfig config{
        require_field(node, key, "host", path),
        require_field(node, key, "action", path),
        require_field(node, key, "api_version", path)
    };
    read_optional_field(node, "display_name", config.display_name);
    return config;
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
    read_optional_field(node, "display_name", settings.display_name);
    net::parse_https_url(settings.base_url);
    if (settings.max_tokens && *settings.max_tokens <= 0) {
        throw std::invalid_argument(key + ".max_tokens must be positive");
    }
    if (settings.temperature && !(*settings.temperature >= 0 && *settings.temperature <= 2)) {
        throw std::invalid_argument(key + ".temperature must be between 0 and 2");
    }
    return settings;
}

MultimodalOcrProviderConfig parse_anthropic_provider(const YAML::Node &node, const std::string &key,
                                                    const std::filesystem::path &path) {
    auto settings = parse_chat_completions_provider(node, key, path);
    settings.protocol = MultimodalProtocol::anthropic;
    if (settings.thinking || (settings.temperature && *settings.temperature > 1)) {
        throw std::invalid_argument(key + " expects no thinking setting and temperature between 0 and 1");
    }
    return settings;
}

template<typename Config>
using ProviderParser = Config (*)(const YAML::Node &, const std::string &, const std::filesystem::path &);

const std::map<std::string, ProviderParser<TencentOcrProviderConfig>> ocr_service_protocols{
    {"tencent_ocr", parse_tencent_provider}
};
const std::map<std::string, ProviderParser<MultimodalOcrProviderConfig>> multimodal_protocols{
    {"chat_completions", parse_chat_completions_provider},
    {"anthropic_messages", parse_anthropic_provider}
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
    if (!settings.migrated_key_base_url.empty()) {
        yaml << YAML::Key << "migrated_key_base_url" << YAML::Value << YAML::DoubleQuoted << settings.migrated_key_base_url;
    }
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

void write_yaml(const std::filesystem::path &path, const YAML::Emitter &yaml) {
    if (!yaml.good()) {
        throw std::runtime_error("cannot serialize OCR configuration");
    }
    const auto directory = path.parent_path();
    if (!directory.empty()) {
        std::filesystem::create_directories(directory);
    }
    const ConfigStagingDirectory staging(directory);
    std::ofstream file(staging.file(), std::ios::binary);
    file << yaml.c_str() << '\n';
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write OCR configuration: " + path.u8string());
    }
    std::filesystem::rename(staging.file(), path);
}

std::filesystem::path credentials_path(const std::filesystem::path &directory) {
    const auto dev = directory / "ocr.dev.yaml";
    return std::filesystem::exists(dev) ? dev : directory / "ocr.yaml";
}

std::filesystem::path override_path(const std::filesystem::path &directory, OcrYamlPart part) {
    return directory / (part == OcrYamlPart::provider ? "ocr.providers.local.yaml" : "ocr.user.yaml");
}

OcrProvidersConfig load_providers_file(const std::filesystem::path &path) {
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

template<typename Config>
void apply_overrides(std::map<std::string, Config> &base, std::map<std::string, Config> changes) {
    for (auto &[name, value] : changes) {
        base.insert_or_assign(name, std::move(value));
    }
}

YAML::Node find_entry(const YAML::Node &root, const ConfigCategory &category, const std::string &name,
                      const char *legacy, const std::filesystem::path &path) {
    if (const auto group = config_section(root, category.key, path)) {
        if (const auto entry = group[name]) {
            return entry;
        }
    }
    return name == category.legacy_instance ? config_section(root, legacy, path) : YAML::Node(YAML::NodeType::Undefined);
}

void validate_keys(const YAML::Node &node, std::initializer_list<std::string_view> allowed) {
    if (!node.IsMap()) {
        throw std::invalid_argument("expected a YAML mapping");
    }
    std::set<std::string> seen;
    for (const auto &entry : node) {
        const auto key = entry.first.as<std::string>();
        if (!entry.second.IsScalar() || !seen.insert(key).second ||
            std::find(allowed.begin(), allowed.end(), key) == allowed.end()) {
            throw std::invalid_argument("unsupported, duplicate, or non-scalar YAML field");
        }
    }
}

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
    const auto base_path = credentials_path(config_dir);
    const auto user_path = override_path(config_dir, OcrYamlPart::credentials);
    auto config = std::filesystem::exists(base_path) ? YamlConfigStore(base_path).load() : OcrConfig{};
    if (std::filesystem::exists(user_path)) {
        auto changes = YamlConfigStore(user_path).load();
        apply_overrides(config.ocr_services, std::move(changes.ocr_services));
        apply_overrides(config.multimodal, std::move(changes.multimodal));
    }
    return config;
}

OcrProvidersConfig load_ocr_providers_config(const std::filesystem::path &config_dir) {
    auto config = load_providers_file(config_dir / "ocr.providers.yaml");
    const auto local = override_path(config_dir, OcrYamlPart::provider);
    if (std::filesystem::exists(local)) {
        auto changes = load_providers_file(local);
        apply_overrides(config.ocr_services, std::move(changes.ocr_services));
        apply_overrides(config.multimodal, std::move(changes.multimodal));
    }
    return config;
}

void migrate_multimodal_protocol_config(const std::filesystem::path &directory, const std::string &legacy_name) {
    if (legacy_name == "openai" || legacy_name == "anthropic") {
        return;
    }
    const auto config = load_ocr_config(directory);
    const auto legacy = config.multimodal.find(legacy_name);
    if (legacy == config.multimodal.end() || legacy->second.api_key.empty()) {
        return;
    }
    const auto target = config.multimodal.find("openai");
    const auto user_path = override_path(directory, OcrYamlPart::credentials);
    if ((target != config.multimodal.end() && !target->second.api_key.empty()) ||
        (std::filesystem::exists(user_path) && YamlConfigStore(user_path).load().multimodal.count("openai") != 0)) {
        return;
    }

    const auto local = override_path(directory, OcrYamlPart::provider);
    auto root = std::filesystem::exists(local) ? load_config_map(local) : YAML::Node(YAML::NodeType::Map);
    const auto legacy_section = legacy_multimodal_section(root);
    const auto current = find_entry(root, multimodal, "openai", legacy_section, local);
    const auto published = directory / "ocr.providers.yaml";
    const auto defaults = load_config_map(published);
    const auto previous = find_entry(root, multimodal, legacy_name, legacy_section, local);
    auto provider = previous ? YAML::Clone(previous) : YAML::Node(YAML::NodeType::Undefined);
    if (!provider) {
        const auto old_default = find_entry(defaults, multimodal, legacy_name, legacy_multimodal_section(defaults), published);
        if (old_default) {
            provider = YAML::Clone(old_default);
        }
    }
    if (!provider) {
        if (legacy_name != "deepseek") {
            return;
        }
        provider = YAML::Load(
            "protocol: chat_completions\nbase_url: https://api.deepseek.com\nmodel: deepseek-flash\n"
            "temperature: 0\nmax_tokens: 8192\nthinking: false\n");
    }
    if (const auto protocol = provider["protocol"]; protocol && protocol.as<std::string>() != "chat_completions") {
        return;
    }
    auto migrated = YAML::Clone(provider);
    migrated["protocol"] = "chat_completions";
    migrated.remove("display_name");
    const OcrProviderYamlStore store(directory);
    if (current) {
        // Retry a migration interrupted between writes without replacing a user-edited endpoint.
        if (YAML::Dump(current) != YAML::Dump(migrated)) {
            return;
        }
    } else {
        store.save(OcrProviderKind::multimodal, "openai", OcrYamlPart::provider, YAML::Dump(migrated));
    }

    YAML::Emitter credentials;
    credentials << YAML::BeginMap;
    auto settings = legacy->second;
    settings.migrated_key_base_url = migrated["base_url"].as<std::string>();
    write_settings(credentials, settings);
    credentials << YAML::Key << "timeout_seconds" << YAML::Value << legacy->second.timeout_seconds << YAML::EndMap;
    store.save(OcrProviderKind::multimodal, "openai", OcrYamlPart::credentials, credentials.c_str());
}

void YamlConfigStore::save(const OcrConfig &config) const {
    YAML::Emitter yaml;
    yaml << YAML::BeginMap;
    write_instances(yaml, ocr_services.key, config.ocr_services);
    write_instances(yaml, multimodal.key, config.multimodal);
    yaml << YAML::EndMap;
    write_yaml(path_, yaml);
}

OcrProviderYamlStore::OcrProviderYamlStore(std::filesystem::path directory) : directory_(std::move(directory)) {}

std::filesystem::path OcrProviderYamlStore::destination(OcrYamlPart part) const {
    return override_path(directory_, part);
}

std::string OcrProviderYamlStore::load(OcrProviderKind kind, const std::string &name, OcrYamlPart part) const {
    const bool service = kind == OcrProviderKind::ocr_service;
    const auto &category = service ? ocr_services : multimodal;
    if (part == OcrYamlPart::credentials) {
        const auto config = load_ocr_config(directory_);
        YAML::Emitter yaml;
        yaml << YAML::BeginMap;
        int timeout;
        if (service) {
            const auto entry = config.ocr_services.find(name);
            const auto settings = entry == config.ocr_services.end() ? TencentOcrConfig{} : entry->second;
            write_settings(yaml, settings);
            timeout = settings.timeout_seconds;
        } else {
            const auto entry = config.multimodal.find(name);
            auto settings = entry == config.multimodal.end() ? MultimodalOcrConfig{} : entry->second;
            settings.migrated_key_base_url.clear();
            write_settings(yaml, settings);
            timeout = settings.timeout_seconds;
        }
        yaml << YAML::Key << "timeout_seconds" << YAML::Value << timeout << YAML::EndMap;
        return std::string(yaml.c_str()) + '\n';
    }

    const auto local = destination(part);
    try {
        if (std::filesystem::exists(local)) {
            const auto root = load_config_map(local);
            const auto node = find_entry(root, category, name, service ? "tencent_ocr" : legacy_multimodal_section(root), local);
            if (node) {
                return YAML::Dump(node) + '\n';
            }
        }
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(local, error);
    }
    if (auto defaults = load_default_provider(kind, name)) {
        return std::move(*defaults);
    }
    throw std::invalid_argument("OCR provider not found: " + name);
}

std::optional<std::string> OcrProviderYamlStore::load_default_provider(OcrProviderKind kind, const std::string &name) const {
    const bool service = kind == OcrProviderKind::ocr_service;
    const auto &category = service ? ocr_services : multimodal;
    const auto path = directory_ / "ocr.providers.yaml";
    try {
        const auto root = load_config_map(path);
        const auto legacy = service ? "tencent_ocr" : legacy_multimodal_section(root);
        const auto node = find_entry(root, category, name, legacy, path);
        if (!node) {
            return std::nullopt;
        }
        if (!node.IsMap()) {
            throw std::invalid_argument("expected an OCR provider mapping: " + name);
        }
        auto result = YAML::Clone(node);
        const auto group = config_section(root, category.key, path);
        if (!group || !static_cast<const YAML::Node &>(group)[name]) {
            result["protocol"] = service ? "tencent_ocr" : "chat_completions";
            if (std::string_view(legacy) == "deepseek_ocr") {
                const auto settings = parse_chat_completions_provider(node, legacy, path);
                result["temperature"] = *settings.temperature;
                result["max_tokens"] = *settings.max_tokens;
                result["thinking"] = *settings.thinking;
            }
        }
        return YAML::Dump(result) + '\n';
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

void OcrProviderYamlStore::reset_provider(OcrProviderKind kind, const std::string &name) const {
    if (!load_default_provider(kind, name)) {
        throw std::invalid_argument("no default OCR provider configuration: " + name);
    }
    const auto path = destination(OcrYamlPart::provider);
    if (!std::filesystem::exists(path)) {
        return;
    }
    const bool service = kind == OcrProviderKind::ocr_service;
    const auto &category = service ? ocr_services : multimodal;
    try {
        auto root = load_config_map(path);
        auto group = config_section(root, category.key, path);
        bool removed = group && group.remove(name);
        if (name == category.legacy_instance) {
            removed |= root.remove(service ? "tencent_ocr" : "multimodal_ocr");
            if (!service) {
                removed |= root.remove("deepseek_ocr");
            }
        }
        if (removed) {
            YAML::Emitter yaml;
            yaml << root;
            write_yaml(path, yaml);
        }
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

void OcrProviderYamlStore::save(OcrProviderKind kind, const std::string &name, OcrYamlPart part,
                              const std::string &text) const {
    const bool service = kind == OcrProviderKind::ocr_service;
    const auto &category = service ? ocr_services : multimodal;
    const auto path = destination(part);
    const auto key = std::string(category.key) + "." + name;
    if (name.empty()) {
        throw std::invalid_argument("expected an OCR provider name");
    }
    try {
        const auto documents = YAML::LoadAll(text);
        if (documents.size() != 1) {
            throw std::invalid_argument("expected one YAML document");
        }
        auto node = documents.front();
        if (part == OcrYamlPart::provider && service) {
            validate_keys(node, {"protocol", "display_name", "host", "action", "api_version"});
            if (require_field(node, key, "protocol", path) != "tencent_ocr") {
                throw std::invalid_argument("expected protocol: tencent_ocr");
            }
            parse_tencent_provider(node, key, path);
        } else if (part == OcrYamlPart::provider) {
            validate_keys(node, {"protocol", "display_name", "base_url", "model", "temperature", "max_tokens", "thinking"});
            const auto protocol = require_field(node, key, "protocol", path);
            const auto parser = multimodal_protocols.find(protocol);
            if (parser == multimodal_protocols.end() || (name == "openai" && protocol != "chat_completions") ||
                (name == "anthropic" && protocol != "anthropic_messages")) {
                throw std::invalid_argument("protocol does not match the multimodal OCR configuration");
            }
            parser->second(node, key, path);
        } else if (service) {
            validate_keys(node, {"secret_id", "secret_key", "region", "timeout_seconds"});
            parse_tencent_settings(node, key, false);
        } else {
            validate_keys(node, {"api_key", "timeout_seconds", "migrated_key_base_url"});
            const auto settings = parse_multimodal_settings(node, key, false);
            if (name == "openai" && settings.migrated_key_base_url.empty() && !settings.api_key.empty()) {
                const auto config = load_ocr_config(directory_);
                const auto previous = config.multimodal.find(name);
                if (previous != config.multimodal.end() && previous->second.api_key == settings.api_key &&
                    !previous->second.migrated_key_base_url.empty()) {
                    node["migrated_key_base_url"] = previous->second.migrated_key_base_url;
                }
            }
        }
        auto root = std::filesystem::exists(path) ? load_config_map(path) : YAML::Node(YAML::NodeType::Map);
        config_section(root, category.key, path);
        root[category.key][name] = node;
        YAML::Emitter yaml;
        yaml << root;
        write_yaml(path, yaml);
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

namespace {

constexpr char translation_services[] = "translation_services";

const char *translation_category(TranslationProviderKind kind) {
    return kind == TranslationProviderKind::language_model ? "language_models" : translation_services;
}

YAML::Node load_translation_entry(const std::filesystem::path &path, const std::string &name,
                                  TranslationProviderKind kind) {
    try {
        const auto group = config_section(load_config_map(path), translation_category(kind), path);
        if (group) {
            return group[name];
        }
        return YAML::Node(YAML::NodeType::Undefined);
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

TencentTranslationConfig parse_translation_credentials(const YAML::Node &node, const std::string &name) {
    validate_keys(node, {"secret_id", "secret_key", "timeout_seconds"});
    TencentTranslationConfig settings;
    read_optional_field(node, "secret_id", settings.secret_id);
    read_optional_field(node, "secret_key", settings.secret_key);
    read_optional_field(node, "timeout_seconds", settings.timeout_seconds);
    validate_timeout(settings.timeout_seconds, name);
    return settings;
}

TencentTranslationProviderConfig parse_translation_provider(const YAML::Node &node, const std::string &name,
                                                            const std::filesystem::path &path) {
    validate_keys(node, {"protocol", "display_name", "host", "action", "api_version"});
    const auto key = std::string(translation_services) + "." + name;
    if (require_field(node, key, "protocol", path) != "tencent_mps") {
        throw std::invalid_argument("unsupported translation protocol for " + key);
    }
    TencentTranslationProviderConfig provider{
        require_field(node, key, "host", path),
        require_field(node, key, "action", path),
        require_field(node, key, "api_version", path),
        name
    };
    read_optional_field(node, "display_name", provider.display_name);
    return provider;
}

ModelApiConfig parse_model_credentials(const YAML::Node &node, const std::string &name) {
    validate_keys(node, {"api_key", "timeout_seconds"});
    ModelApiConfig settings;
    settings.timeout_seconds = 60;
    read_optional_field(node, "api_key", settings.api_key);
    read_optional_field(node, "timeout_seconds", settings.timeout_seconds);
    validate_timeout(settings.timeout_seconds, name);
    return settings;
}

ModelApiProviderConfig parse_translation_model(const YAML::Node &node, const std::string &name,
                                               const std::filesystem::path &path) {
    validate_keys(node, {"protocol", "base_url", "model", "temperature", "max_tokens", "thinking"});
    const auto key = std::string("language_models.") + name;
    const auto protocol = require_field(node, key, "protocol", path);
    if (name == "openai" && protocol == "chat_completions") {
        return parse_chat_completions_provider(node, key, path);
    }
    if (name == "anthropic" && protocol == "anthropic_messages") {
        return parse_anthropic_provider(node, key, path);
    }
    throw std::invalid_argument("protocol does not match " + key);
}

} // namespace

TranslationYamlStore::TranslationYamlStore(std::filesystem::path directory) : directory_(std::move(directory)) {}

std::filesystem::path TranslationYamlStore::default_path(TranslationYamlPart part) const {
    return directory_ / (part == TranslationYamlPart::provider ? "translation.providers.yaml" : "translation.yaml");
}

std::filesystem::path TranslationYamlStore::destination(TranslationYamlPart part) const {
    return directory_ / (part == TranslationYamlPart::provider ? "translation.providers.local.yaml" : "translation.user.yaml");
}

std::map<std::string, std::string> TranslationYamlStore::providers() const {
    const auto path = default_path(TranslationYamlPart::provider);
    try {
        const auto group = config_section(load_config_map(path), translation_services, path);
        std::map<std::string, std::string> providers;
        if (group) {
            for (const auto &entry : group) {
                const auto name = entry.first.as<std::string>();
                const auto provider = parse_translation_provider(entry.second, name, path);
                providers.emplace(name, provider.display_name);
            }
        }
        return providers;
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

std::string TranslationYamlStore::load(const std::string &name, TranslationYamlPart part,
                                      TranslationProviderKind kind) const {
    const auto local = destination(part);
    if (std::filesystem::exists(local)) {
        if (const auto node = load_translation_entry(local, name, kind)) {
            return YAML::Dump(node) + '\n';
        }
    }
    const auto path = default_path(part);
    if (const auto node = load_translation_entry(path, name, kind)) {
        return YAML::Dump(node) + '\n';
    }
    throw std::invalid_argument("translation provider not found: " + name);
}

std::string TranslationYamlStore::default_provider(const std::string &name, TranslationProviderKind kind) const {
    if (const auto node = load_translation_entry(default_path(TranslationYamlPart::provider), name, kind)) {
        return YAML::Dump(node) + '\n';
    }
    throw std::invalid_argument("no default translation provider configuration: " + name);
}

TencentTranslationConfig TranslationYamlStore::credentials(const std::string &name) const {
    return parse_translation_credentials(YAML::Load(load(name, TranslationYamlPart::credentials)), name);
}

TencentTranslationProviderConfig TranslationYamlStore::provider(const std::string &name) const {
    return parse_translation_provider(YAML::Load(load(name, TranslationYamlPart::provider)),
                                      name, destination(TranslationYamlPart::provider));
}

ModelApiConfig TranslationYamlStore::model_credentials(const std::string &name) const {
    return parse_model_credentials(
        YAML::Load(load(name, TranslationYamlPart::credentials, TranslationProviderKind::language_model)), name);
}

ModelApiProviderConfig TranslationYamlStore::model_provider(const std::string &name) const {
    return parse_translation_model(
        YAML::Load(load(name, TranslationYamlPart::provider, TranslationProviderKind::language_model)),
        name, destination(TranslationYamlPart::provider));
}

void TranslationYamlStore::save(const std::string &name, TranslationYamlPart part, const std::string &text,
                                TranslationProviderKind kind) const {
    const auto path = destination(part);
    try {
        const auto documents = YAML::LoadAll(text);
        if (documents.size() != 1) {
            throw std::invalid_argument("expected one YAML document");
        }
        const auto &node = documents.front();
        if (kind == TranslationProviderKind::language_model) {
            if (part == TranslationYamlPart::provider) {
                parse_translation_model(node, name, path);
            } else {
                parse_model_credentials(node, name);
            }
        } else if (part == TranslationYamlPart::provider) {
            parse_translation_provider(node, name, path);
        } else {
            parse_translation_credentials(node, name);
        }
        auto root = std::filesystem::exists(path) ? load_config_map(path) : YAML::Node(YAML::NodeType::Map);
        const auto *category = translation_category(kind);
        config_section(root, category, path);
        root[category][name] = node;
        YAML::Emitter yaml;
        yaml << root;
        write_yaml(path, yaml);
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}

void TranslationYamlStore::reset_provider(const std::string &name, TranslationProviderKind kind) const {
    const auto path = destination(TranslationYamlPart::provider);
    if (!std::filesystem::exists(path)) {
        return;
    }
    try {
        auto root = load_config_map(path);
        auto group = config_section(root, translation_category(kind), path);
        if (group && group.remove(name)) {
            YAML::Emitter yaml;
            yaml << root;
            write_yaml(path, yaml);
        }
    } catch (const YAML::Exception &error) {
        throw invalid_yaml(path, error);
    }
}
