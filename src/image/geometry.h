#pragma once

#include <array>

struct ImagePoint {
    double x;
    double y;

    constexpr bool operator==(const ImagePoint &other) const noexcept {
        return x == other.x && y == other.y;
    }
};

// 从阅读方向上的左上角开始，依次为右上、右下、左下。
using TextQuad = std::array<ImagePoint, 4>;
using ImageTransform = std::array<double, 9>; // 按行排列的 3×3 齐次矩阵

constexpr TextQuad rectangle_quad(double left, double top, double right, double bottom) noexcept {
    return {{{left, top}, {right, top}, {right, bottom}, {left, bottom}}};
}
