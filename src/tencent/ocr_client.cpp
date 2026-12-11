#include "ocr_client.h"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

namespace {

using Json = nlohmann::json;
constexpr char content_type[] = "application/json; charset=utf-8";
constexpr char signed_headers[] = "content-type;host;x-tc-action";

static void check_crypto(NTSTATUS status) {
    if (status < 0) {
        throw std::runtime_error("Windows cryptography failed while signing Tencent OCR request");
    }
}

static std::string sha256(std::string_view data, std::string_view key = {}) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    check_crypto(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
                                            key.empty() ? 0 : BCRYPT_ALG_HANDLE_HMAC_FLAG));
    const auto close_algorithm = [](BCRYPT_ALG_HANDLE handle) { BCryptCloseAlgorithmProvider(handle, 0); };
    const std::unique_ptr<void, decltype(close_algorithm)> owned_algorithm(algorithm, close_algorithm);

    BCRYPT_HASH_HANDLE hash = nullptr;
    auto *secret = reinterpret_cast<PUCHAR>(const_cast<char *>(key.data()));
    check_crypto(BCryptCreateHash(algorithm, &hash, nullptr, 0, secret,
                                 static_cast<ULONG>(key.size()), 0));
    const std::unique_ptr<void, decltype(&BCryptDestroyHash)> owned_hash(hash, BCryptDestroyHash);
    auto *bytes = reinterpret_cast<PUCHAR>(const_cast<char *>(data.data()));
    check_crypto(BCryptHashData(hash, bytes, static_cast<ULONG>(data.size()), 0));
    std::string digest(32, '\0');
    check_crypto(BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(digest.data()),
                                 static_cast<ULONG>(digest.size()), 0));
    return digest;
}

static std::string hex(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

static std::string ascii_lower(std::string value) {
    for (auto &ch : value) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return value;
}

static std::string make_headers(const TencentOcrConfig &config, const TencentOcrProviderConfig &provider,
                                const std::string &payload) {
    const auto now = std::chrono::system_clock::now();
    const auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    char date[11]{};
    if (gmtime_s(&utc, &time) != 0 || std::strftime(date, sizeof(date), "%Y-%m-%d", &utc) == 0) {
        throw std::runtime_error("cannot determine UTC date for Tencent OCR request");
    }
    const std::string timestamp_text = std::to_string(timestamp);

    // TC3 对请求体和规范化请求分别做 SHA-256。
    const std::string canonical = std::string("POST\n/\n\ncontent-type:") + content_type +
        "\nhost:" + provider.host + "\nx-tc-action:" + ascii_lower(provider.action) + "\n\n" +
        signed_headers + "\n" + hex(sha256(payload));
    const std::string scope = std::string(date) + "/ocr/tc3_request";
    const std::string to_sign = "TC3-HMAC-SHA256\n" + timestamp_text + "\n" + scope + "\n" +
        hex(sha256(canonical));

    const auto date_key = sha256(date, "TC3" + config.secret_key);
    const auto service_key = sha256("ocr", date_key);
    const auto signing_key = sha256("tc3_request", service_key);
    const auto signature = hex(sha256(to_sign, signing_key));
    std::string headers = std::string("Content-Type: ") + content_type +
        "\r\nX-TC-Action: " + provider.action + "\r\nX-TC-Version: " + provider.api_version +
        "\r\nX-TC-Timestamp: " + timestamp_text +
        "\r\nAuthorization: TC3-HMAC-SHA256 Credential=" + config.secret_id + "/" + scope +
        ", SignedHeaders=" + signed_headers + ", Signature=" + signature + "\r\n";
    if (!config.region.empty()) {
        headers += "X-TC-Region: " + config.region + "\r\n";
    }
    return headers;
}

static std::string base64(const std::vector<unsigned char> &image) {
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    const auto size = static_cast<DWORD>(image.size());
    DWORD length = 0;
    if (!CryptBinaryToStringA(image.data(), size, flags, nullptr, &length)) {
        throw std::runtime_error("cannot size Tencent OCR image Base64");
    }
    std::string encoded(length, '\0');
    if (!CryptBinaryToStringA(image.data(), size, flags, encoded.data(), &length)) {
        throw std::runtime_error("cannot encode Tencent OCR image as Base64");
    }
    encoded.resize(length);
    return encoded;
}

static void check_http(bool ok, const char *operation) {
    if (!ok) {
        const auto error = GetLastError();
        throw std::runtime_error(std::string("Tencent OCR: ") + operation +
                                 " failed (WinHTTP " + std::to_string(error) + ")");
    }
}

struct HttpResponse {
    DWORD status;
    std::string body;
};

static HttpResponse post(const std::string &host, const std::string &headers, std::string &payload, int timeout) {
    using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    Handle session(WinHttpOpen(L"ak_ocr", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    check_http(static_cast<bool>(session), "open session");
    check_http(WinHttpSetTimeouts(session.get(), timeout, timeout, timeout, timeout), "set timeouts");

    const std::wstring server(host.begin(), host.end());
    Handle connection(WinHttpConnect(session.get(), server.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0),
                      WinHttpCloseHandle);
    check_http(static_cast<bool>(connection), "connect");

    Handle request(WinHttpOpenRequest(connection.get(), L"POST", L"/", nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE),
                   WinHttpCloseHandle);
    check_http(static_cast<bool>(request), "open request");
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
    check_http(WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled,
                                sizeof(disabled)), "disable redirects");

    const std::wstring wide_headers(headers.begin(), headers.end());
    const auto size = static_cast<DWORD>(payload.size());
    check_http(WinHttpSendRequest(request.get(), wide_headers.c_str(),
                                  static_cast<DWORD>(wide_headers.size()),
                                  payload.data(), size, size, 0), "send request");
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
            throw std::runtime_error("Tencent OCR response exceeds the size limit");
        }
        response.body.append(buffer, bytes_read);
    }
}

static TencentOcrResponse parse_response(const HttpResponse &response) {
    try {
        const auto root = Json::parse(response.body);
        const auto &body = root.at("Response");
        TencentOcrResponse result;
        result.request_id = body.value("RequestId", "");
        if (const auto error = body.find("Error"); error != body.end()) {
            throw std::runtime_error("Tencent OCR error: " + error->at("Code").get<std::string>() +
                                     " (RequestId: " + result.request_id + ")");
        }
        if (response.status != 200) {
            throw std::runtime_error("Tencent OCR HTTP " + std::to_string(response.status));
        }
        for (const auto &item : body.at("TextDetections").get_ref<const Json::array_t &>()) {
            TencentOcrLine line{};
            line.text = item.at("DetectedText").get<std::string>();
            line.confidence = item.at("Confidence").get<int>();
            const auto &points = item.at("Polygon");
            if (line.confidence < 0 || line.confidence > 100 || !points.is_array() ||
                points.size() != line.polygon.size()) {
                throw std::runtime_error("Tencent OCR returned an invalid score or polygon");
            }
            for (std::size_t i = 0; i < line.polygon.size(); ++i) {
                line.polygon[i] = {points[i].at("X").get<int>(), points[i].at("Y").get<int>()};
            }
            result.lines.push_back(std::move(line));
        }
        return result;
    } catch (const Json::exception &) {
        throw std::runtime_error("Tencent OCR returned an invalid response (HTTP " +
                                 std::to_string(response.status) + ")");
    }
}

static bool is_header_token(std::string_view value) {
    return value.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == std::string_view::npos;
}

} // namespace

TencentOcrClient::TencentOcrClient(TencentOcrConfig config, TencentOcrProviderConfig provider)
    : config_(std::move(config)), provider_(std::move(provider)) {
    if (config_.secret_id.empty() || config_.secret_key.empty()) {
        throw std::invalid_argument("Tencent OCR requires secret_id and secret_key");
    }
    if (!is_header_token(config_.secret_id) || !is_header_token(config_.region)) {
        throw std::invalid_argument("Tencent OCR secret_id or region has invalid characters");
    }
    if (config_.timeout_seconds <= 0 || config_.timeout_seconds > std::numeric_limits<int>::max() / 1000) {
        throw std::invalid_argument("Tencent OCR timeout is outside the supported range");
    }
    if (provider_.host.empty() || provider_.host.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.") != std::string::npos) {
        throw std::invalid_argument("Tencent OCR requires a valid provider host");
    }
    if (provider_.action.empty() || !is_header_token(provider_.action) ||
        provider_.api_version.empty() || !is_header_token(provider_.api_version)) {
        throw std::invalid_argument("Tencent OCR requires a valid provider action and API version");
    }
    provider_.host = ascii_lower(std::move(provider_.host));
}

TencentOcrResponse TencentOcrClient::recognize(const std::vector<unsigned char> &image) const {
    if (image.empty() || image.size() > max_image_bytes) {
        throw std::invalid_argument("Tencent OCR image is empty or exceeds the upload limit");
    }
    auto payload = Json{{"ImageBase64", base64(image)}}.dump();
    const auto headers = make_headers(config_, provider_, payload);
    return parse_response(post(provider_.host, headers, payload, config_.timeout_seconds * 1000));
}
