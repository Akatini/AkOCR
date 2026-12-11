#include "ocr_backend.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "image/encoded_image.h"

TencentOcrBackend::TencentOcrBackend(const TencentOcrConfig &config, const TencentOcrProviderConfig &provider)
    : client_(config, provider) {}

OcrResult TencentOcrBackend::recognize(const std::filesystem::path &image_path, OcrTimings *timings) {
    const auto image = load_encoded_image(image_path, TencentOcrClient::max_image_bytes);
    OcrResult result;
    auto &page = result.page;
    page.image_width = image.width;
    page.image_height = image.height;

    using Clock = std::chrono::steady_clock;
    const auto start = timings ? Clock::now() : Clock::time_point{};
    auto response = client_.recognize(image.bytes);
    if (timings) {
        timings->remote_request.elapsed = Clock::now() - start;
        timings->remote_request.calls = 1;
    }
    result.request_id = std::move(response.request_id);

    page.regions.reserve(response.lines.size());
    for (auto &line : response.lines) {
        TextQuad polygon{};
        int left = page.image_width;
        int top = page.image_height;
        int right = 0;
        int bottom = 0;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const auto &point = line.polygon[i];
            polygon[i] = {static_cast<double>(point.x), static_cast<double>(point.y)};
            left = std::min(left, std::clamp(point.x, 0, page.image_width));
            top = std::min(top, std::clamp(point.y, 0, page.image_height));
            right = std::max(right, std::clamp(point.x, 0, page.image_width));
            bottom = std::max(bottom, std::clamp(point.y, 0, page.image_height));
        }
        const TextBox box{left, top, right, bottom, -1.0f, polygon}; // 腾讯云只提供识别分数
        OcrRecognition recognition{box, {}, std::move(line.text),
                                   line.confidence / 100.0f, true, false, OcrGeometrySource::ocr_service};
        OcrRegion region{box, {}, {}};
        region.recognitions.push_back(std::move(recognition));
        page.regions.push_back(std::move(region));
    }
    return result;
}
