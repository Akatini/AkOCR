#include "local_translation.h"

#include <windows.h>
#include <winhttp.h>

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
        WinHttpOpen(L"local-translation-example", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0),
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

std::string LocalTranslator::translate(std::string_view text, std::string_view target_language) const {
    return translate({std::string(text), std::string(target_language)});
}

std::string LocalTranslator::translate(const TranslationRequest &request) const {
    if (request.text.find_first_not_of(" \t\r\n") == std::string::npos ||
        request.target_language.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("text and target language must not be blank");
    }

    std::string prompt;
    if (request.context.find_first_not_of(" \t\r\n") == std::string::npos) {
        prompt = u8"将以下文本翻译为" + request.target_language + u8"，只输出译文。\n\n";
    } else {
        prompt = u8"【背景信息】\n" + request.context +
                 u8"\n\n请结合背景信息。将以下待翻译文本翻译为" + request.target_language +
                 u8"。只输出待翻译文本的译文。\n\n【待翻译文本】\n";
    }
    prompt.append(request.text);

    auto payload = Json{
        {"messages", Json::array({{{"role", "user"}, {"content", prompt}}})},
        {"temperature", 0},
        {"max_tokens", 1024},
    }.dump();

    const auto response = Json::parse(post_completion(port_, payload));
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
