#pragma once

#include <array>

struct ImagePoint {
    double x;
    double y;
};

// 从阅读方向上的左上角开始，依次为右上、右下、左下。
using TextQuad = std::array<ImagePoint, 4>;
