#pragma once

#include <string>
#include <string_view>

#include "crop.h"

struct OcrTextFragment;

struct ImageTextStyle {
    std::wstring font_family = L"Microsoft YaHei";
    bool bold = false;
};

class ImageTextEditor {
public:
    // 单行纯色文字与背景。片段须带实际识别裁图的原图变换。
    RgbImage replace(const RgbImage &source, const OcrTextFragment &fragment,
                     std::string_view replacement, const ImageTextStyle &style = {}) const;
};
