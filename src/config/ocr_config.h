#pragma once

#include "model_api_config.h"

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
using MultimodalProtocol = ModelProtocol;

struct TencentOcrProviderConfig {
    std::string host;
    std::string action;
    std::string api_version;
    std::string display_name;
};

using MultimodalOcrProviderConfig = ModelApiProviderConfig;

struct OcrProvidersConfig {
    std::map<std::string, TencentOcrProviderConfig> ocr_services;
    std::map<std::string, MultimodalOcrProviderConfig> multimodal;
};
