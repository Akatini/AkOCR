#pragma once

#include "ocr/backend.h"
#include "ocr_client.h"

class TencentOcrBackend final : public OcrBackend {
public:
    TencentOcrBackend(const TencentOcrConfig &config, const TencentOcrProviderConfig &provider);
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings *timings) override;

private:
    TencentOcrClient client_;
};
