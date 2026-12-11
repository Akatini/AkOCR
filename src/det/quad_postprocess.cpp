#include "quad_postprocess.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

double cross(ImagePoint first, ImagePoint middle, ImagePoint last) {
    return (middle.x - first.x) * (last.y - first.y) - (middle.y - first.y) * (last.x - first.x);
}

double dot(ImagePoint point, ImagePoint axis) {
    return point.x * axis.x + point.y * axis.y;
}

std::vector<ImagePoint> component_hull(const DetProbabilityMap &map, const std::vector<std::size_t> &component) {
    // 同一行只有最左和最右的前景像素可能位于凸包边界。
    std::vector<int> left(map.height, map.width);
    std::vector<int> right(map.height, -1);
    for (auto index : component) {
        const auto x = static_cast<int>(index % map.width);
        const auto y = index / map.width;
        left[y] = std::min(left[y], x);
        right[y] = std::max(right[y], x);
    }
    std::vector<ImagePoint> points;
    for (int y = 0; y < map.height; ++y) {
        if (right[y] >= 0) {
            points.push_back({left[y] + 0.5, y + 0.5});
            if (right[y] > left[y]) {
                points.push_back({right[y] + 0.5, y + 0.5});
            }
        }
    }
    std::sort(points.begin(), points.end(), [](const ImagePoint &a, const ImagePoint &b) {
        return a.x == b.x ? a.y < b.y : a.x < b.x;
    });
    std::vector<ImagePoint> hull;
    const auto append = [&](auto begin, auto end, std::size_t fixed) {
        for (auto point = begin; point != end; ++point) {
            while (hull.size() >= fixed + 2 && cross(hull[hull.size() - 2], hull.back(), *point) <= 0) {
                hull.pop_back();
            }
            hull.push_back(*point);
        }
        if (!hull.empty()) {
            hull.pop_back();
        }
    };
    append(points.begin(), points.end(), 0);
    append(points.rbegin(), points.rend(), hull.size());
    return hull;
}

struct Projection {
    double min = std::numeric_limits<double>::infinity();
    double max = -std::numeric_limits<double>::infinity();

    double span() const { return max - min; }
};

Projection projection(const std::vector<ImagePoint> &points, ImagePoint axis) {
    Projection result;
    for (const auto &point : points) {
        const double value = dot(point, axis);
        result.min = std::min(result.min, value);
        result.max = std::max(result.max, value);
    }
    return result;
}

struct RotatedBox {
    ImagePoint horizontal;
    ImagePoint vertical;
    Projection x;
    Projection y;

    TextQuad corners(double margin = 0) const {
        auto quad = rectangle_quad(x.min - margin, y.min - margin, x.max + margin, y.max + margin);
        for (auto &point : quad) {
            point = {horizontal.x * point.x + vertical.x * point.y,
                     horizontal.y * point.x + vertical.y * point.y};
        }
        return quad;
    }
};

std::optional<RotatedBox> fit_rotated_box(const std::vector<ImagePoint> &hull, bool horizontal_box_accepted) {
    if (hull.size() < 3) {
        return std::nullopt;
    }
    double best_area = std::numeric_limits<double>::infinity();
    ImagePoint horizontal{};
    for (std::size_t i = 0; i < hull.size(); ++i) {
        const auto a = hull[i];
        const auto b = hull[(i + 1) % hull.size()];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const ImagePoint axis{(b.x - a.x) / length, (b.y - a.y) / length};
        const ImagePoint perpendicular{-axis.y, axis.x};
        const auto x = projection(hull, axis);
        const auto y = projection(hull, perpendicular);
        const double area = x.span() * y.span();
        if (area < best_area) {
            best_area = area;
            horizontal = x.span() >= y.span() ? axis : perpendicular;
        }
    }
    if (horizontal.x < 0 || (horizontal.x == 0 && horizontal.y < 0)) {
        horizontal = {-horizontal.x, -horizontal.y};
    }
    const ImagePoint vertical{-horizontal.y, horizontal.x};
    auto x = projection(hull, horizontal);
    auto y = projection(hull, vertical);
    // 凸包取自像素中心，把最外层像素的面积也纳入检测框。
    const double inset = (std::abs(horizontal.x) + std::abs(horizontal.y)) * 0.5;
    x.min -= inset;
    x.max += inset;
    y.min -= inset;
    y.max += inset;
    // 近方形的单字难从轮廓判断方向。水平框通过时，轻微倾斜也保留原裁剪。
    constexpr double sin_five_degrees = 0.0871557427476582;
    constexpr double min_directional_aspect = 1.75;
    if (x.span() < min_directional_aspect * y.span() ||
        (horizontal_box_accepted && std::abs(horizontal.y) <= sin_five_degrees)) {
        return std::nullopt;
    }
    return RotatedBox{horizontal, vertical, x, y};
}

float score_inside_box(const DetProbabilityMap &map, const RotatedBox &box) {
    const auto bounds = TextBox::from_quad(box.corners(), 0);
    double total = 0;
    std::size_t count = 0;
    for (int y = std::max(bounds.top, 0); y < std::min(bounds.bottom, map.height); ++y) {
        const auto row = static_cast<std::size_t>(y) * map.width;
        for (int x = std::max(bounds.left, 0); x < std::min(bounds.right, map.width); ++x) {
            const ImagePoint point{x + 0.5, y + 0.5};
            const double along = dot(point, box.horizontal);
            const double across = dot(point, box.vertical);
            if (along >= box.x.min && along <= box.x.max && across >= box.y.min && across <= box.y.max) {
                total += map.pixels[row + x];
                ++count;
            }
        }
    }
    return count > 0 ? static_cast<float>(total / count) : 0.0f;
}

std::optional<TextQuad> to_source(TextQuad quad, const DetProbabilityMap &map) {
    const double sx = static_cast<double>(map.image_width) / map.width;
    const double sy = static_cast<double>(map.image_height) / map.height;
    for (auto &point : quad) {
        point.x = std::clamp(point.x * sx, 0.0, static_cast<double>(map.image_width));
        point.y = std::clamp(point.y * sy, 0.0, static_cast<double>(map.image_height));
    }
    for (std::size_t i = 0; i < quad.size(); ++i) {
        const auto a = quad[i];
        const auto b = quad[(i + 1) % quad.size()];
        if (cross(a, b, quad[(i + 2) % quad.size()]) <= 1e-9 ||
            std::hypot(b.x - a.x, b.y - a.y) < 1.0) {
            return std::nullopt;
        }
    }
    return quad;
}

} // namespace

std::optional<DetectedTextRegion> make_oriented_region(const DetProbabilityMap &map,
                                                       const std::vector<std::size_t> &component,
                                                       bool horizontal_box_accepted) {
    const auto box = fit_rotated_box(component_hull(map, component), horizontal_box_accepted);
    if (!box) {
        return std::nullopt;
    }
    const auto detected = to_source(box->corners(), map);
    if (!detected) {
        return std::nullopt;
    }
    const double width = box->x.span();
    const double height = box->y.span();
    // DB unclip 的面积 / 周长 × 2，对旋转矩形可直接扩大局部边界。
    const double margin = width * height / (width + height);
    const auto crop = to_source(box->corners(margin), map);
    const float score = score_inside_box(map, *box);
    return DetectedTextRegion{TextBox::from_quad(*detected, score), crop.value_or(*detected)};
}
