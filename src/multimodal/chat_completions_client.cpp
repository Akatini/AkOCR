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

ChatCompletionsResponse parse_messages_response(const net::HttpResponse &response) {
    if (response.status != 200) {
        throw std::runtime_error("Anthropic Messages HTTP " + std::to_string(response.status));
    }
    try {
        const auto body = Json::parse(response.body);
        if (body.at("stop_reason") != "end_turn") {
            throw std::runtime_error("Anthropic Messages did not finish normally");
        }
        std::string text;
        for (const auto &block : body.at("content").get_ref<const Json::array_t &>()) {
            if (block.at("type") == "text") {
                text += block.at("text").get<std::string>();
            }
        }
        if (text.empty()) {
            throw std::runtime_error("Anthropic Messages returned no text");
        }
        // Messages returns plain text even when the prompt requests JSON.
        const auto first = text.find_first_not_of(" \t\r\n");
        const auto last = text.find_last_not_of(" \t\r\n");
        if (first != std::string::npos && text.compare(first, 3, "```") == 0 &&
            last >= first + 6 && text.compare(last - 2, 3, "```") == 0) {
            const auto newline = text.find('\n', first + 3);
            if (newline != std::string::npos && newline < last - 2) {
                text = text.substr(newline + 1, last - 3 - newline);
            }
        }
        return {std::move(text), body.value("id", "")};
    } catch (const Json::exception &) {
        throw std::runtime_error("invalid Anthropic Messages response");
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
    if (!config.migrated_key_base_url.empty()) {
        const auto original = net::parse_https_url(config.migrated_key_base_url);
        if (original.host != endpoint_.host || original.port != endpoint_.port) {
            throw std::invalid_argument("the migrated API key belongs to the previous endpoint; enter the key for this endpoint");
        }
    }
    while (!endpoint_.path.empty() && endpoint_.path.back() == L'/') {
        endpoint_.path.pop_back();
    }
    headers_ = "Content-Type: application/json; charset=utf-8\r\n";
    if (provider_.protocol == MultimodalProtocol::anthropic) {
        if (provider_.thinking || (provider_.temperature && *provider_.temperature > 1)) {
            throw std::invalid_argument("Anthropic OCR expects no thinking setting and temperature between 0 and 1");
        }
        endpoint_.path += L"/messages";
        headers_ += "anthropic-version: 2023-06-01\r\nx-api-key: " + config.api_key + "\r\n";
    } else {
        endpoint_.path += L"/chat/completions";
        headers_ += "Authorization: Bearer " + config.api_key + "\r\n";
    }
    timeout_ms_ = config.timeout_seconds * 1000;
}

ChatCompletionsResponse ChatCompletionsClient::complete(std::string_view instruction,
                                                        const std::vector<unsigned char> &image) const {
    if (image.empty() || image.size() > max_image_bytes) {
        throw std::invalid_argument("multimodal OCR image is empty or exceeds the upload limit");
    }
    const bool anthropic = provider_.protocol == MultimodalProtocol::anthropic;
    const auto *mime = image_mime_type(image);
    auto base64 = net::encode_base64(image);
    Json image_content = anthropic
        ? Json{{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", mime}, {"data", std::move(base64)}}}}
        : Json{{"type", "image_url"}, {"image_url", {{"url", std::string("data:") + mime + ";base64," + base64}}}};
    const Json instruction_content{{"type", "text"}, {"text", std::string(instruction)}};
    auto content = anthropic ? Json::array({std::move(image_content), instruction_content})
                             : Json::array({instruction_content, std::move(image_content)});
    Json request{
        {"model", provider_.model},
        {"messages", Json::array({{{"role", "user"}, {"content", std::move(content)}}})}
    };
    if (!anthropic) {
        request["response_format"] = {{"type", "json_object"}};
    }
    if (provider_.thinking) {
        request["thinking"] = {{"type", *provider_.thinking ? "enabled" : "disabled"}};
    }
    if (provider_.temperature) {
        request["temperature"] = *provider_.temperature;
    }
    if (anthropic || provider_.max_tokens) {
        request["max_tokens"] = provider_.max_tokens.value_or(4096);
    }
    auto payload = request.dump();
    const auto response = net::post_https(endpoint_, headers_, payload, timeout_ms_);
    return anthropic ? parse_messages_response(response) : parse_response(response);
}
