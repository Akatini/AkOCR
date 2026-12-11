#include "ocr_backend.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <utility>

#include "stb/stb_image.h"

TencentOcrBackend::TencentOcrBackend(const TencentOcrConfig &config, const TencentOcrProviderConfig &provider)
    : client_(config, provider) {}

OcrResult TencentOcrBackend::recognize(const std::filesystem::path &image_path, OcrTimings *timings) {
    std::ifstream file(image_path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("cannot open Tencent OCR image: " + image_path.u8string());
    }
    const auto size = static_cast<std::streamoff>(file.tellg());
    if (size <= 0 || size > static_cast<std::streamoff>(TencentOcrClient::max_image_bytes)) {
        throw std::runtime_error("Tencent OCR image is empty or exceeds the upload limit");
    }
    std::vector<unsigned char> image(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(image.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("cannot read Tencent OCR image: " + image_path.u8string());
    }

    OcrResult result;
    auto &page = result.page;
    if (!stbi_info_from_memory(image.data(), static_cast<int>(image.size()),
                              &page.image_width, &page.image_height, nullptr)) {
        throw std::runtime_error("cannot determine Tencent OCR image dimensions: " + image_path.u8string());
    }

    using Clock = std::chrono::steady_clock;
    const auto start = timings ? Clock::now() : Clock::time_point{};
    auto response = client_.recognize(image);
    if (timings) {
        timings->remote_request.elapsed = Clock::now() - start;
        timings->remote_request.calls = 1;
    }
    result.request_id = std::move(response.request_id);

    page.regions.reserve(response.lines.size());
    for (auto &line : response.lines) {
        std::array<OcrPoint, 4> polygon{};
        int left = page.image_width;
        int top = page.image_height;
        int right = 0;
        int bottom = 0;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const auto &point = line.polygon[i];
            polygon[i] = {point.x, point.y};
            left = std::min(left, std::clamp(point.x, 0, page.image_width));
            top = std::min(top, std::clamp(point.y, 0, page.image_height));
            right = std::max(right, std::clamp(point.x, 0, page.image_width));
            bottom = std::max(bottom, std::clamp(point.y, 0, page.image_height));
        }
        const TextBox box{left, top, right, bottom, -1.0f}; // 腾讯云只提供识别分数
        OcrRecognition recognition{box, {left, top, right, bottom}, std::move(line.text),
                                   line.confidence / 100.0f, true, false, polygon};
        OcrRegion region{box, {}, {}};
        region.recognitions.push_back(std::move(recognition));
        page.regions.push_back(std::move(region));
    }
    return result;
}
