#include "ocr_client.h"

#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "net/base64.h"
#include "net/https.h"
#include "net/tencent_tc3.h"

namespace {

using Json = nlohmann::json;
static TencentOcrResponse parse_response(const net::HttpResponse &response) {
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
    provider_.host = tencent_tc3::ascii_lower(std::move(provider_.host));
}

TencentOcrResponse TencentOcrClient::recognize(const std::vector<unsigned char> &image) const {
    if (image.empty() || image.size() > max_image_bytes) {
        throw std::invalid_argument("Tencent OCR image is empty or exceeds the upload limit");
    }
    auto payload = Json{{"ImageBase64", net::encode_base64(image)}}.dump();
    const auto headers = tencent_tc3::headers_for({config_.secret_id, config_.secret_key, provider_.host,
        provider_.action, provider_.api_version, "ocr", config_.region}, payload);
    const net::HttpsEndpoint endpoint{std::wstring(provider_.host.begin(), provider_.host.end()), 443, L"/"};
    return parse_response(net::post_https(endpoint, headers, payload, config_.timeout_seconds * 1000));
}
