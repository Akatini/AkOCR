#pragma once

#include "ocr/backend.h"
#include "chat_completions_client.h"

class MultimodalOcrBackend final : public OcrBackend {
public:
    MultimodalOcrBackend(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider);
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings *timings) override;

private:
    ChatCompletionsClient client_;
};
