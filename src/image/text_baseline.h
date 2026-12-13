#pragma once

#include <cstddef>
#include <vector>

#include "crop.h"
#include "geometry.h"

struct OcrResult;

struct TextBaselineFragment {
    std::size_t line_index;
    std::size_t fragment_index;
};

struct TextBaseline {
    ImagePoint start;
    ImagePoint end;
    std::size_t line_index; // 对应这条基线的首个 OcrResult::text_lines 下标。
    bool estimated_from_pixels;
    std::vector<TextBaselineFragment> fragments{};
};

// 在原图坐标中为已识别的文字行生成基线。起点和终点沿文字阅读方向排列。
std::vector<TextBaseline> estimate_text_baselines(const RgbImage &source, const OcrResult &recognition);
