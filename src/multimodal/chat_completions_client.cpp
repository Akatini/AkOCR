#include "chat_completions_client.h"

#include <algorithm>
#include <iterator>
#include <stdexcept>

#include "net/base64.h"

namespace {

const char *image_mime_type(const std::vector<unsigned char> &image) {
    constexpr unsigned char png[]{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    if (image.size() >= sizeof(png) && std::equal(std::begin(png), std::end(png), image.begin())) {
        return "image/png";
    }
    if (image.size() >= 3 && image[0] == 0xff && image[1] == 0xd8 && image[2] == 0xff) {
        return "image/jpeg";
    }
    if (image.size() >= 6 &&
        (std::equal(image.begin(), image.begin() + 6, "GIF87a") ||
         std::equal(image.begin(), image.begin() + 6, "GIF89a"))) {
        return "image/gif";
    }
    throw std::invalid_argument("multimodal OCR supports PNG, JPEG and GIF images");
}

} // namespace

ChatCompletionsClient::ChatCompletionsClient(const MultimodalOcrConfig &config,
                                             const MultimodalOcrProviderConfig &provider)
    : api_({config.api_key, config.timeout_seconds}, provider), protocol_(provider.protocol) {
    if (!config.migrated_key_base_url.empty()) {
        const auto original = net::parse_https_url(config.migrated_key_base_url);
        if (original.host != api_.endpoint().host || original.port != api_.endpoint().port) {
            throw std::invalid_argument("the migrated API key belongs to the previous endpoint; enter the key for this endpoint");
        }
    }
}

ChatCompletionsResponse ChatCompletionsClient::complete(std::string_view instruction,
                                                        const std::vector<unsigned char> &image) const {
    if (image.empty() || image.size() > max_image_bytes) {
        throw std::invalid_argument("multimodal OCR image is empty or exceeds the upload limit");
    }
    const auto *mime = image_mime_type(image);
    auto response = api_.complete(api_.image_payload(instruction, mime, net::encode_base64(image)));
    if (protocol_ == ModelProtocol::anthropic) {
        auto &text = response.text;
        // Some models wrap the OCR JSON in a Markdown code block.
        const auto first = text.find_first_not_of(" \t\r\n");
        const auto last = text.find_last_not_of(" \t\r\n");
        if (first != std::string::npos && text.compare(first, 3, "```") == 0 &&
            last >= first + 6 && text.compare(last - 2, 3, "```") == 0) {
            const auto newline = text.find('\n', first + 3);
            if (newline != std::string::npos && newline < last - 2) {
                text = text.substr(newline + 1, last - 3 - newline);
            }
        }
    }
    return response;
}
