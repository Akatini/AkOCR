#pragma once

#include <array>
#include <optional>

#include "crop.h"

struct OcrResult;

struct ImageTextOutlineStyle {
    std::optional<std::array<unsigned char, 3>> color; // RGB，空值时按原图局部选色。
    int thickness = 0; // 像素，0 表示自动。
};

RgbImage draw_text_outlines(const RgbImage &source, const OcrResult &recognition,
                            const ImageTextOutlineStyle &style);
