#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "config/ocr_config.h"
#include "net/model_api.h"

using ChatCompletionsResponse = net::ModelResponse;

class ChatCompletionsClient {
public:
    ChatCompletionsClient(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider);

    static constexpr std::size_t max_image_bytes = 32 * 1024 * 1024;
    ChatCompletionsResponse complete(std::string_view instruction, const std::vector<unsigned char> &image) const;

private:
    net::ModelApi api_;
    ModelProtocol protocol_;
};
