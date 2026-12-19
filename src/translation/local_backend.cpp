#include "local_backend.h"

#include "batch_payload.h"
#include "engine.h"
#include "text_policy.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace {

using HttpHandle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Json = nlohmann::json;

void check_http(bool success, const char *operation) {
    if (!success) {
        const auto error = GetLastError();
        throw std::runtime_error(std::string(operation) + " failed (WinHTTP " + std::to_string(error) + ")");
    }
}

HttpHandle http_handle(HINTERNET handle, const char *operation) {
    check_http(handle != nullptr, operation);
    return HttpHandle(handle, WinHttpCloseHandle);
}

std::string post_completion(std::uint16_t port, std::string &payload) {
    if (payload.size() > (std::numeric_limits<DWORD>::max)()) {
        throw std::length_error("translation request is too large");
    }

    const auto session = http_handle(
        WinHttpOpen(L"ak-translation", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0),
        "open HTTP session");
    check_http(WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 60000), "set HTTP timeouts");
    const auto connection = http_handle(
        WinHttpConnect(session.get(), L"127.0.0.1", port, 0), "connect to localhost");
    const auto request = http_handle(
        WinHttpOpenRequest(connection.get(), L"POST", L"/v1/chat/completions",
                           nullptr, nullptr, WINHTTP_DEFAULT_ACCEPT_TYPES, 0),
        "open completion request");

    DWORD disabled_features = WINHTTP_DISABLE_REDIRECTS;
    check_http(WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE,
                                &disabled_features, sizeof(disabled_features)),
               "disable HTTP redirects");

    const auto size = static_cast<DWORD>(payload.size());
    check_http(WinHttpSendRequest(request.get(), L"Content-Type: application/json; charset=utf-8",
                                  static_cast<DWORD>(-1), payload.data(), size, size, 0),
               "send request to llama-server");
    check_http(WinHttpReceiveResponse(request.get(), nullptr), "receive completion response");

    DWORD status = 0;
    DWORD status_size = sizeof(status);
    check_http(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                   WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX),
               "read HTTP status");
    if (status != 200) {
        throw std::runtime_error("llama-server returned HTTP " + std::to_string(status));
    }

    std::string body;
    char buffer[4096];
    DWORD read = 0;
    do {
        check_http(WinHttpReadData(request.get(), buffer, sizeof(buffer), &read), "read completion response");
        body.append(buffer, read);
    } while (read != 0);
    return body;
}

} // namespace

std::string LocalTranslationBackend::translate(const TranslationRequest &request) const {
    auto payload = completion_payload(request);
    const auto translated = completion_text(post_completion(port_, payload));
    const auto phrases = translation_text::untranslated_english_phrases(request.text, translated, request.target_language);
    std::string result = translated;
    // Bound extra local calls for dense screenshots with many short labels.
    const auto count = std::min<std::size_t>(phrases.size(), 2);
    for (auto index = count; index > 0; --index) {
        const auto &phrase = phrases[index - 1];
        try {
            auto phrase_payload = completion_payload({phrase.lowercase_text, request.target_language});
            const auto replacement = completion_text(post_completion(port_, phrase_payload));
            if (translation_text::can_keep_original(replacement, request.target_language)) {
                result.replace(phrase.start, phrase.lowercase_text.size(), replacement);
            }
        } catch (const std::runtime_error &) {
            // A failed supplemental request must not discard the complete first response.
        } catch (const Json::exception &) {
        }
    }
    return result;
}

std::vector<std::optional<std::string>> LocalTranslationBackend::translate_batch(const TranslationBatchRequest &request) const {
    const std::string prompt =
        u8"将 items 中标为 translate:true 的 text 翻译为 target_language。组内原文和 context 提供语境。"
        u8"普通词即使全大写也要翻译。保留原文中的数字、条件及 protected_terms 的大小写。"
        u8"每项保留自己的 id 和语义，不合并或拆分。只输出 JSON 对象，包含 items 数组。"
        u8"数组的每项包含整数 id 和字符串 text，text 必须填写对应的实际翻译结果。"
        u8"translate:false 的项目只供参考，无需返回。\n\n" + translation_batch_input(request);
    auto payload = Json{
        {"messages", Json::array({{{"role", "user"}, {"content", prompt}}})},
        {"temperature", 0},
        {"max_tokens", 1024},
    }.dump();
    try {
        return translation_batch_output(completion_text(post_completion(port_, payload)), request);
    } catch (const Json::exception &) {
        throw std::runtime_error("invalid llama-server batch response");
    }
}

std::string LocalTranslationBackend::completion_payload(const TranslationRequest &request) {
    std::string prompt;
    const auto terms = translation_text::protected_terms(request.text);
    const bool mixed = translation_text::mixes_han_and_latin(request.text);
    const bool has_context = request.context.find_first_not_of(" \t\r\n") != std::string::npos;
    if (!has_context) {
        prompt = u8"将以下文本翻译为" + request.target_language + u8"，只输出译文。";
    } else {
        prompt = u8"【背景信息】\n" + request.context +
                 u8"\n【背景结束】\n\n请结合背景信息。将以下待翻译文本翻译为" + request.target_language +
                 u8"。只输出待翻译文本的译文，保留正文的信息和条件。";
    }
    if (mixed) {
        prompt += u8"\n同一句混用多种语言时，保留已是目标语言的部分和技术缩写，翻译其他语言的普通词句，包括全大写的普通词。";
    }
    if (!terms.empty()) {
        prompt += u8"\n保留以下词项及其大小写：" + terms;
    }
    prompt += has_context || mixed || !terms.empty() ? u8"\n\n【待翻译文本】\n" : "\n\n";
    prompt += translation_text::normalize_english_case(request.text, request.target_language);

    return Json{
        {"messages", Json::array({{{"role", "user"}, {"content", prompt}}})},
        {"temperature", 0},
        {"max_tokens", 1024},
    }.dump();

}

std::string LocalTranslationBackend::completion_text(std::string_view body) {
    const auto response = Json::parse(body);
    const auto &choice = response.at("choices").at(0);
    const auto finish_reason = choice.at("finish_reason").get<std::string>();
    if (finish_reason != "stop") {
        throw std::runtime_error("translation did not complete: " + finish_reason);
    }
    auto translation = choice.at("message").at("content").get<std::string>();
    if (translation.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::runtime_error("llama-server returned an empty translation");
    }
    return translation;
}
