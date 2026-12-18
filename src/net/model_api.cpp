#include "model_api.h"

#include <limits>
#include <stdexcept>
#include <utility>

#include <nlohmann/json.hpp>

namespace net {
namespace {

using Json = nlohmann::json;

Json model_request(const ModelApiProviderConfig &provider, Json messages) {
    Json request{{"model", provider.model}, {"messages", std::move(messages)}};
    if (provider.thinking) {
        request["thinking"] = {{"type", *provider.thinking ? "enabled" : "disabled"}};
    }
    if (provider.temperature) {
        request["temperature"] = *provider.temperature;
    }
    if (provider.protocol == ModelProtocol::anthropic || provider.max_tokens) {
        request["max_tokens"] = provider.max_tokens.value_or(4096);
    }
    return request;
}

} // namespace

ModelApi::ModelApi(const ModelApiConfig &config, const ModelApiProviderConfig &provider) : provider_(provider) {
    if (config.api_key.empty() || config.api_key.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~+/=") != std::string::npos) {
        throw std::invalid_argument("model API requires a valid api_key");
    }
    if (config.timeout_seconds <= 0 || config.timeout_seconds > std::numeric_limits<int>::max() / 1000) {
        throw std::invalid_argument("model API timeout is outside the supported range");
    }
    if (provider.model.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("model API requires a model");
    }
    if (provider.max_tokens && *provider.max_tokens <= 0) {
        throw std::invalid_argument("model API max_tokens must be positive");
    }
    if (provider.temperature && !(*provider.temperature >= 0 && *provider.temperature <= 2)) {
        throw std::invalid_argument("model API temperature must be between 0 and 2");
    }
    endpoint_ = parse_https_url(provider.base_url);
    while (!endpoint_.path.empty() && endpoint_.path.back() == L'/') {
        endpoint_.path.pop_back();
    }
    headers_ = "Content-Type: application/json; charset=utf-8\r\n";
    if (provider.protocol == ModelProtocol::anthropic) {
        if (provider.thinking || (provider.temperature && *provider.temperature > 1)) {
            throw std::invalid_argument("Anthropic Messages expects no thinking setting and temperature between 0 and 1");
        }
        endpoint_.path += L"/messages";
        headers_ += "anthropic-version: 2023-06-01\r\nx-api-key: " + config.api_key + "\r\n";
    } else {
        endpoint_.path += L"/chat/completions";
        headers_ += "Authorization: Bearer " + config.api_key + "\r\n";
    }
    timeout_ms_ = config.timeout_seconds * 1000;
}

std::string ModelApi::text_payload(std::string_view instruction, std::string_view text) const {
    auto messages = Json::array();
    const bool anthropic = provider_.protocol == ModelProtocol::anthropic;
    if (!anthropic) {
        messages.push_back({{"role", "system"}, {"content", instruction}});
    }
    messages.push_back({{"role", "user"}, {"content", text}});
    auto request = model_request(provider_, std::move(messages));
    if (anthropic) {
        request["system"] = instruction;
    }
    return request.dump();
}

std::string ModelApi::image_payload(std::string_view instruction, std::string_view mime, std::string_view base64) const {
    const bool anthropic = provider_.protocol == ModelProtocol::anthropic;
    Json image_content = anthropic
        ? Json{{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", mime}, {"data", base64}}}}
        : Json{{"type", "image_url"}, {"image_url", {{"url", "data:" + std::string(mime) + ";base64," + std::string(base64)}}}};
    const Json instruction_content{{"type", "text"}, {"text", instruction}};
    auto content = anthropic ? Json::array({std::move(image_content), instruction_content})
                             : Json::array({instruction_content, std::move(image_content)});
    auto request = model_request(provider_, Json::array({{{"role", "user"}, {"content", std::move(content)}}}));
    if (!anthropic) {
        request["response_format"] = {{"type", "json_object"}};
    }
    return request.dump();
}

ModelResponse ModelApi::complete(std::string payload) const {
    const auto response = post_https(endpoint_, headers_, payload, timeout_ms_);
    return parse_response(provider_.protocol, response.status, response.body);
}

ModelResponse ModelApi::parse_response(ModelProtocol protocol, unsigned long status, std::string_view response) {
    const bool anthropic = protocol == ModelProtocol::anthropic;
    const std::string name = anthropic ? "Anthropic Messages" : "Chat Completions";
    if (status != 200) {
        throw std::runtime_error(name + " HTTP " + std::to_string(status));
    }
    try {
        const auto body = Json::parse(response);
        if (!anthropic) {
            const auto &choice = body.at("choices").at(0);
            const auto reason = choice.at("finish_reason").get<std::string>();
            if (reason == "length") {
                throw std::runtime_error(name + " output exceeded the token limit");
            }
            if (reason != "stop") {
                throw std::runtime_error(name + " did not finish normally");
            }
            return {choice.at("message").at("content").get<std::string>(), body.value("id", "")};
        }

        const auto reason = body.at("stop_reason").get<std::string>();
        if (reason == "max_tokens") {
            throw std::runtime_error(name + " output exceeded the token limit");
        }
        if (reason != "end_turn") {
            throw std::runtime_error(name + " did not finish normally");
        }
        std::string text;
        for (const auto &block : body.at("content").get_ref<const Json::array_t &>()) {
            if (block.at("type") == "text") {
                text += block.at("text").get<std::string>();
            }
        }
        if (text.empty()) {
            throw std::runtime_error(name + " returned no text");
        }
        return {std::move(text), body.value("id", "")};
    } catch (const Json::exception &) {
        throw std::runtime_error("invalid " + name + " response");
    }
}

} // namespace net
