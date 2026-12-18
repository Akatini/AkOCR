#pragma once

#include <map>
#include <optional>
#include <string>

struct TencentOcrConfig {
    std::string secret_id;
    std::string secret_key;
    std::string region;
    int timeout_seconds = 15;
};

struct MultimodalOcrConfig {
    std::string api_key;
    int timeout_seconds = 30;
    std::string migrated_key_base_url;
};

struct OcrConfig {
    std::map<std::string, TencentOcrConfig> ocr_services;
    std::map<std::string, MultimodalOcrConfig> multimodal;
};

enum class OcrProviderKind { ocr_service, multimodal };
enum class MultimodalProtocol { openai, anthropic };

struct TencentOcrProviderConfig {
    std::string host;
    std::string action;
    std::string api_version;
    std::string display_name;
};

struct MultimodalOcrProviderConfig {
    std::string base_url;
    std::string model;
    std::optional<double> temperature;
    std::optional<int> max_tokens;
    std::optional<bool> thinking;
    std::string display_name;
    MultimodalProtocol protocol = MultimodalProtocol::openai;
};

struct OcrProvidersConfig {
    std::map<std::string, TencentOcrProviderConfig> ocr_services;
    std::map<std::string, MultimodalOcrProviderConfig> multimodal;
};
