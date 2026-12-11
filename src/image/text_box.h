#pragma once

#include <optional>

#include "geometry.h"

struct TextBox {
    int left;
    int top;
    int right;   // 不包含
    int bottom;  // 不包含
    float score;
    // 检测器返回四点时，保留与外接矩形处于同一坐标系的原始几何。
    std::optional<TextQuad> polygon{};

    static TextBox from_quad(const TextQuad &quad, float score) noexcept;
};
