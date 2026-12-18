#include "tencent_backend.h"

#include "engine.h"
#include "net/tencent_tc3.h"

#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

namespace {

using Json = nlohmann::json;
constexpr std::size_t max_characters = 1999;

bool header_token(std::string_view value, std::string_view alphabet) {
    return !value.empty() && value.find_first_not_of(alphabet) == std::string_view::npos;
}

std::string_view target_code(std::string_view language) {
    constexpr std::pair<std::string_view, std::string_view> languages[] = {
        {"简体中文", "zh"}, {"繁體中文", "zh-TW"}, {"英语", "en"}, {"日语", "ja"},
        {"韩语", "ko"}, {"法语", "fr"}, {"德语", "de"}
    };
    for (const auto &[label, code] : languages) {
        if (language == label || language == code) {
            return code;
        }
    }
    throw std::invalid_argument("腾讯云文本翻译不支持所选目标语言。");
}

bool is_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

} // namespace

TencentTranslationBackend::TencentTranslationBackend(TencentTranslationConfig config,
                                                     TencentTranslationProviderConfig provider)
    : config_(std::move(config)), provider_(std::move(provider)) {
    constexpr std::string_view tokens = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
    if (!header_token(config_.secret_id, tokens) ||
        config_.secret_key.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("请检查腾讯云文本翻译的 SecretId 和 SecretKey。");
    }
    if (config_.timeout_seconds <= 0 || config_.timeout_seconds > std::numeric_limits<int>::max() / 1000) {
        throw std::invalid_argument("腾讯云文本翻译的超时设置超出范围。");
    }
    if (!header_token(provider_.host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.") ||
        !header_token(provider_.action, tokens) || !header_token(provider_.api_version, tokens)) {
        throw std::invalid_argument("请检查腾讯云文本翻译的接口地址、动作和版本。");
    }
    provider_.host = tencent_tc3::ascii_lower(std::move(provider_.host));
    endpoint_ = {std::wstring(provider_.host.begin(), provider_.host.end()), 443, L"/"};
}

std::string TencentTranslationBackend::payload_for(std::string_view text, std::string_view target_language) const {
    return Json{{"SourceText", text}, {"Source", "auto"}, {"Target", target_code(target_language)}}.dump();
}

std::string TencentTranslationBackend::headers_for(std::string_view payload) const {
    return tencent_tc3::headers_for({config_.secret_id, config_.secret_key, provider_.host,
        provider_.action, provider_.api_version, "mps", {}}, payload);
}

std::string TencentTranslationBackend::response_text(unsigned long status, std::string_view body) {
    try {
        const auto root = Json::parse(body);
        const auto &response = root.at("Response");
        if (const auto error = response.find("Error"); error != response.end()) {
            throw std::runtime_error("腾讯云文本翻译失败：" + error->at("Code").get<std::string>() +
                                     " (RequestId: " + response.value("RequestId", "") + ")");
        }
        if (status != 200) {
            throw std::runtime_error("腾讯云文本翻译 HTTP " + std::to_string(status));
        }
        auto translated = response.at("TargetText").get<std::string>();
        if (translated.find_first_not_of(" \t\r\n") == std::string::npos) {
            throw std::runtime_error("腾讯云文本翻译返回了空译文。");
        }
        return translated;
    } catch (const Json::exception &) {
        throw std::runtime_error("腾讯云文本翻译返回了无效响应 (HTTP " + std::to_string(status) + ")");
    }
}

std::vector<TencentTranslationBackend::TextPart> TencentTranslationBackend::split_text(std::string_view text) {
    std::vector<TextPart> parts;
    while (!text.empty()) {
        std::size_t end = 0;
        std::size_t last_space = 0;
        for (std::size_t count = 0; end < text.size() && count < max_characters; ++count) {
            if (is_space(text[end])) {
                last_space = end;
            }
            do {
                ++end;
            } while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80);
        }
        if (end < text.size() && last_space > end / 2) {
            end = last_space;
        }
        auto content_end = end;
        while (content_end > 0 && is_space(text[content_end - 1])) {
            --content_end;
        }
        while (end < text.size() && is_space(text[end])) {
            ++end;
        }
        parts.push_back({text.substr(0, content_end), text.substr(content_end, end - content_end)});
        text.remove_prefix(end);
    }
    return parts;
}

std::chrono::milliseconds TencentTranslationBackend::reserve_request() {
    using Clock = std::chrono::steady_clock;
    static std::mutex mutex;
    static Clock::time_point next;
    const std::lock_guard<std::mutex> lock(mutex);
    const auto now = Clock::now();
    const auto slot = next > now ? next : now;
    next = slot + std::chrono::milliseconds(200);
    return std::chrono::ceil<std::chrono::milliseconds>(slot - now);
}

std::string TencentTranslationBackend::translate(const TranslationRequest &request) const {
    std::string translated;
    for (const auto &part : split_text(request.text)) {
        if (!part.text.empty()) {
            auto payload = payload_for(part.text, request.target_language);
            std::this_thread::sleep_for(reserve_request());
            const auto response = net::post_https(endpoint_, headers_for(payload), payload, timeout_ms());
            translated += response_text(response.status, response.body);
        }
        translated += part.separator;
    }
    return translated;
}
