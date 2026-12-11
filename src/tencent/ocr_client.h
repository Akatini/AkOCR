#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "config/ocr_config.h"

struct TencentOcrLine {
    struct Point {
        int x;
        int y;
    };
    std::string text;
    int confidence;
    std::array<Point, 4> polygon;
};

struct TencentOcrResponse {
    std::string request_id;
    std::vector<TencentOcrLine> lines;
};

class TencentOcrClient {
public:
    TencentOcrClient(TencentOcrConfig config, TencentOcrProviderConfig provider);

    // 上限按腾讯云的 Base64 长度限制换算。
    static constexpr std::size_t max_image_bytes = 10 * 1024 * 1024 / 4 * 3;

    TencentOcrResponse recognize(const std::vector<unsigned char> &image) const;

private:
    TencentOcrConfig config_;
    TencentOcrProviderConfig provider_;
};
