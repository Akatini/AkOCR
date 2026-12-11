#include "chat_completions_client.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

#include <nlohmann/json.hpp>

#include "net/base64.h"

namespace {

using Json = nlohmann::json;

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

ChatCompletionsResponse parse_response(const net::HttpResponse &response) {
    if (response.status != 200) {
        throw std::runtime_error("Chat Completions HTTP " + std::to_string(response.status));
    }
    try {
        const auto body = Json::parse(response.body);
        const auto &choice = body.at("choices").at(0);
        const auto reason = choice.at("finish_reason").get<std::string>();
        if (reason == "length") {
            throw std::runtime_error("Chat Completions output exceeded the token limit");
        }
        if (reason != "stop") {
            throw std::runtime_error("Chat Completions did not finish normally");
        }
        return {choice.at("message").at("content").get<std::string>(), body.value("id", "")};
    } catch (const Json::exception &) {
        throw std::runtime_error("invalid Chat Completions response");
    }
}

}

ChatCompletionsClient::ChatCompletionsClient(const MultimodalOcrConfig &config,
                                             const MultimodalOcrProviderConfig &provider)
    : provider_(provider) {
    if (config.api_key.empty() || config.api_key.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~+/=") != std::string::npos) {
        throw std::invalid_argument("multimodal OCR requires a valid api_key");
    }
    if (config.timeout_seconds <= 0 || config.timeout_seconds > std::numeric_limits<int>::max() / 1000) {
        throw std::invalid_argument("multimodal OCR timeout is outside the supported range");
    }
    if (provider_.model.empty()) {
        throw std::invalid_argument("multimodal OCR requires a model");
    }
    if (provider_.max_tokens && *provider_.max_tokens <= 0) {
        throw std::invalid_argument("multimodal OCR max_tokens must be positive");
    }
    if (provider_.temperature && !(*provider_.temperature >= 0 && *provider_.temperature <= 2)) {
        throw std::invalid_argument("multimodal OCR temperature must be between 0 and 2");
    }
    endpoint_ = net::parse_https_url(provider.base_url);
    while (!endpoint_.path.empty() && endpoint_.path.back() == L'/') {
        endpoint_.path.pop_back();
    }
    endpoint_.path += L"/chat/completions";
    headers_ = "Content-Type: application/json; charset=utf-8\r\nAuthorization: Bearer " + config.api_key + "\r\n";
    timeout_ms_ = config.timeout_seconds * 1000;
}

ChatCompletionsResponse ChatCompletionsClient::complete(std::string_view instruction,
                                                        const std::vector<unsigned char> &image) const {
    if (image.empty() || image.size() > max_image_bytes) {
        throw std::invalid_argument("multimodal OCR image is empty or exceeds the upload limit");
    }
    std::string data_url = std::string("data:") + image_mime_type(image) + ";base64,";
    data_url += net::encode_base64(image);

    const auto content = Json::array({
        {{"type", "text"}, {"text", std::string(instruction)}},
        {{"type", "image_url"}, {"image_url", {{"url", std::move(data_url)}}}}
    });
    Json request{
        {"model", provider_.model},
        {"response_format", {{"type", "json_object"}}},
        {"messages", Json::array({{{"role", "user"}, {"content", content}}})}
    };
    if (provider_.thinking) {
        request["thinking"] = {{"type", *provider_.thinking ? "enabled" : "disabled"}};
    }
    if (provider_.temperature) {
        request["temperature"] = *provider_.temperature;
    }
    if (provider_.max_tokens) {
        request["max_tokens"] = *provider_.max_tokens;
    }
    auto payload = request.dump();
    return parse_response(net::post_https(endpoint_, headers_, payload, timeout_ms_));
}
