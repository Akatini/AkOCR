#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "config/ocr_config.h"
#include "net/https.h"

struct ChatCompletionsResponse {
    std::string text;
    std::string request_id;
};

class ChatCompletionsClient {
public:
    ChatCompletionsClient(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider);

    static constexpr std::size_t max_image_bytes = 32 * 1024 * 1024;
    ChatCompletionsResponse complete(std::string_view instruction, const std::vector<unsigned char> &image) const;

private:
    net::HttpsEndpoint endpoint_;
    MultimodalOcrProviderConfig provider_;
    std::string headers_;
    int timeout_ms_;
};
