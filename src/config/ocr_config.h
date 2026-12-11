#pragma once

#include <string>

struct TencentOcrConfig {
    std::string secret_id;
    std::string secret_key;
    std::string region;
    int timeout_seconds = 15;
};

struct OcrConfig {
    TencentOcrConfig tencent_ocr;
};

struct TencentOcrProviderConfig {
    std::string host;
    std::string action;
    std::string api_version;
};

struct OcrProvidersConfig {
    TencentOcrProviderConfig tencent_ocr;
};
