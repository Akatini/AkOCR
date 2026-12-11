#include "https.h"

#include <windows.h>
#include <winhttp.h>

#include <memory>
#include <stdexcept>
#include <utility>

namespace net {

namespace {

void check_http(bool ok, const char *operation) {
    if (!ok) {
        const auto error = GetLastError();
        throw std::runtime_error(std::string(operation) +
                                 " failed (WinHTTP " + std::to_string(error) + ")");
    }
}

}

HttpsEndpoint parse_https_url(const std::string &url) {
    if (url.empty() || url.find_first_of("?#\\") != std::string::npos ||
        url.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~:/[]%!$&'()*+,;=@") !=
            std::string::npos) {
        throw std::invalid_argument("expected an HTTPS base URL without credentials, query or fragment");
    }
    const std::wstring wide_url(url.begin(), url.end());
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wide_url.c_str(), 0, ICU_REJECT_USERPWD, &parts) ||
        parts.nScheme != INTERNET_SCHEME_HTTPS || parts.dwHostNameLength == 0 || parts.nPort == 0) {
        throw std::invalid_argument("expected an HTTPS base URL without credentials, query or fragment");
    }
    std::wstring path;
    if (parts.dwUrlPathLength != 0) {
        path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    }
    return {std::wstring(parts.lpszHostName, parts.dwHostNameLength), parts.nPort, std::move(path)};
}

HttpResponse post_https(const HttpsEndpoint &endpoint, const std::string &headers,
                        std::string &payload, int timeout_ms) {
    using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    Handle session(WinHttpOpen(L"ak_ocr", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    check_http(static_cast<bool>(session), "open HTTPS session");
    check_http(WinHttpSetTimeouts(session.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms), "set timeouts");

    Handle connection(WinHttpConnect(session.get(), endpoint.host.c_str(), endpoint.port, 0),
                      WinHttpCloseHandle);
    check_http(static_cast<bool>(connection), "connect");

    Handle request(WinHttpOpenRequest(connection.get(), L"POST", endpoint.path.c_str(), nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE),
                   WinHttpCloseHandle);
    check_http(static_cast<bool>(request), "open request");
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
    check_http(WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled,
                                sizeof(disabled)), "disable redirects");

    const std::wstring wide_headers(headers.begin(), headers.end());
    const auto size = static_cast<DWORD>(payload.size());
    check_http(WinHttpSendRequest(request.get(), wide_headers.c_str(),
                                  static_cast<DWORD>(wide_headers.size()), payload.data(), size, size, 0),
               "send request");
    check_http(WinHttpReceiveResponse(request.get(), nullptr), "receive response");

    HttpResponse response{};
    DWORD status_size = sizeof(response.status);
    check_http(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                  WINHTTP_HEADER_NAME_BY_INDEX, &response.status, &status_size,
                                  WINHTTP_NO_HEADER_INDEX), "read HTTP status");
    constexpr std::size_t max_response_bytes = 16 * 1024 * 1024;
    char buffer[8192];
    for (;;) {
        DWORD bytes_read = 0;
        check_http(WinHttpReadData(request.get(), buffer, sizeof(buffer), &bytes_read), "read response");
        if (bytes_read == 0) {
            return response;
        }
        if (response.body.size() + bytes_read > max_response_bytes) {
            throw std::runtime_error("HTTPS response exceeds the size limit");
        }
        response.body.append(buffer, bytes_read);
    }
}

}
