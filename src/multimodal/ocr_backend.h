#pragma once

#include <memory>

#include "ocr/backend.h"
#include "chat_completions_client.h"

class MultimodalOcrBackend final : public OcrBackend {
public:
    MultimodalOcrBackend(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider);
    MultimodalOcrBackend(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider,
                         const std::filesystem::path &detector_model);
    ~MultimodalOcrBackend() override;
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings *timings) override;

private:
    struct Detection;
    OcrResult recognize_with_detector(const std::filesystem::path &image_path, OcrTimings *timings);

    ChatCompletionsClient client_;
    std::unique_ptr<Detection> detection_;
};
