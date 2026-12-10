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
