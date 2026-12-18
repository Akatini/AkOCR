#include "tencent_tc3.h"

#include <windows.h>
#include <bcrypt.h>

#include <chrono>
#include <ctime>
#include <memory>
#include <stdexcept>

namespace tencent_tc3 {

constexpr char content_type[] = "application/json; charset=utf-8";
constexpr char signed_headers[] = "content-type;host;x-tc-action";

static void check_crypto(NTSTATUS status) {
    if (status < 0) {
        throw std::runtime_error("Windows cryptography failed while signing Tencent Cloud request");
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

std::string ascii_lower(std::string value) {
    for (auto &ch : value) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return value;
}

std::string headers_for(const Request &request, std::string_view payload) {
    const auto now = std::chrono::system_clock::now();
    const auto timestamp = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    char date[11]{};
    if (gmtime_s(&utc, &time) != 0 || std::strftime(date, sizeof(date), "%Y-%m-%d", &utc) == 0) {
        throw std::runtime_error("cannot determine UTC date for Tencent Cloud request");
    }
    const std::string timestamp_text = std::to_string(timestamp);

    // TC3 对请求体和规范化请求分别做 SHA-256。
    const std::string canonical = std::string("POST\n/\n\ncontent-type:") + content_type +
        "\nhost:" + request.host + "\nx-tc-action:" + ascii_lower(request.action) + "\n\n" +
        signed_headers + "\n" + hex(sha256(payload));
    const std::string scope = std::string(date) + "/" + request.service + "/tc3_request";
    const std::string to_sign = "TC3-HMAC-SHA256\n" + timestamp_text + "\n" + scope + "\n" +
        hex(sha256(canonical));

    const auto date_key = sha256(date, "TC3" + request.secret_key);
    const auto service_key = sha256(request.service, date_key);
    const auto signing_key = sha256("tc3_request", service_key);
    const auto signature = hex(sha256(to_sign, signing_key));
    std::string headers = std::string("Content-Type: ") + content_type +
        "\r\nX-TC-Action: " + request.action + "\r\nX-TC-Version: " + request.version +
        "\r\nX-TC-Timestamp: " + timestamp_text +
        "\r\nAuthorization: TC3-HMAC-SHA256 Credential=" + request.secret_id + "/" + scope +
        ", SignedHeaders=" + signed_headers + ", Signature=" + signature + "\r\n";
    if (!request.region.empty()) {
        headers += "X-TC-Region: ";
        headers += request.region;
        headers += "\r\n";
    }
    return headers;
}

} // namespace tencent_tc3
