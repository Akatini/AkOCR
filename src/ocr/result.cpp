#include "result.h"

#include <cmath>

std::optional<double> OcrGeometry::angle_degrees() const noexcept {
    if (!polygon) {
        return std::nullopt;
    }
    const auto &[tl, tr, br, bl] = *polygon;
    const double dx = (tr.x - tl.x) + (br.x - bl.x);
    const double dy = (tr.y - tl.y) + (br.y - bl.y);
    if (!std::isfinite(dx) || !std::isfinite(dy) || (dx == 0.0 && dy == 0.0)) {
        return std::nullopt;
    }
    constexpr double degrees_per_radian = 180.0 / 3.14159265358979323846;
    return std::atan2(-dy, dx) * degrees_per_radian;
}

OcrCropGeometry OcrCropGeometry::from_rectangle(OcrRect bounds) noexcept {
    const double left = bounds.left;
    const double top = bounds.top;
    return {bounds, rectangle_quad(left, top, bounds.right, bounds.bottom),
            bounds.right - bounds.left, bounds.bottom - bounds.top,
            {1, 0, left, 0, 1, top, 0, 0, 1}};
}
