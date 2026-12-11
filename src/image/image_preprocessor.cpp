#include "image_preprocessor.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void validate_quad(const TextQuad &quad, int width, int height) {
    for (const auto &point : quad) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
            point.x < 0 || point.y < 0 || point.x > width || point.y > height) {
            throw std::invalid_argument("text quad is outside the source image");
        }
    }
    for (std::size_t i = 0; i < quad.size(); ++i) {
        const auto a = quad[i];
        const auto b = quad[(i + 1) % quad.size()];
        const auto c = quad[(i + 2) % quad.size()];
        const double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (cross <= 1e-9) {
            throw std::invalid_argument("text quad must be convex and clockwise");
        }
    }
}

int edge_size(ImagePoint a, ImagePoint b, ImagePoint c, ImagePoint d) {
    const double size = std::round(std::max(std::hypot(b.x - a.x, b.y - a.y),
                                            std::hypot(d.x - c.x, d.y - c.y)));
    if (size < 1 || size > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("invalid rectified text dimensions");
    }
    return static_cast<int>(size);
}

ImageTransform rectangle_to_quad(const TextQuad &quad, int width, int height) {
    const auto &[tl, tr, br, bl] = quad;
    // 先求单位正方形到四边形的映射，再把输入从像素坐标缩放到单位正方形。
    const double dx1 = tr.x - br.x;
    const double dx2 = bl.x - br.x;
    const double dx3 = tl.x - tr.x + br.x - bl.x;
    const double dy1 = tr.y - br.y;
    const double dy2 = bl.y - br.y;
    const double dy3 = tl.y - tr.y + br.y - bl.y;
    const double denominator = dx1 * dy2 - dx2 * dy1;
    const double g = (dx3 * dy2 - dx2 * dy3) / denominator;
    const double h = (dx1 * dy3 - dx3 * dy1) / denominator;
    return {
        (tr.x * (1 + g) - tl.x) / width, (bl.x * (1 + h) - tl.x) / height, tl.x,
        (tr.y * (1 + g) - tl.y) / width, (bl.y * (1 + h) - tl.y) / height, tl.y,
        g / width, h / height, 1
    };
}

} // namespace

ImageTransform invert_image_transform(const ImageTransform &m) {
    ImageTransform result{
        m[4] * m[8] - m[5] * m[7], m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
        m[5] * m[6] - m[3] * m[8], m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
        m[3] * m[7] - m[4] * m[6], m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]
    };
    const double determinant = m[0] * result[0] + m[1] * result[3] + m[2] * result[6];
    if (determinant == 0.0 || !std::isfinite(determinant)) {
        throw std::invalid_argument("text quad has no inverse transform");
    }
    for (auto &value : result) {
        value /= determinant;
    }
    return result;
}

namespace {

void sample_rgb(const unsigned char *rgb, int width, int height, ImagePoint point, unsigned char *target) {
    const double x = std::clamp(point.x - 0.5, 0.0, width - 1.0);
    const double y = std::clamp(point.y - 0.5, 0.0, height - 1.0);
    const int left = static_cast<int>(x);
    const int top = static_cast<int>(y);
    const int right = std::min(left + 1, width - 1);
    const int bottom = std::min(top + 1, height - 1);
    const double wx = x - left;
    const double wy = y - top;
    const auto sample = [&](int sx, int sy, int channel) {
        return rgb[(static_cast<std::size_t>(sy) * width + sx) * 3 + channel];
    };
    for (int c = 0; c < 3; ++c) {
        const double upper = (1 - wx) * sample(left, top, c) + wx * sample(right, top, c);
        const double lower = (1 - wx) * sample(left, bottom, c) + wx * sample(right, bottom, c);
        target[c] = static_cast<unsigned char>(std::lround((1 - wy) * upper + wy * lower));
    }
}

} // namespace

ImagePoint transform_point(const ImageTransform &transform, ImagePoint point) {
    const auto &[a, b, c, d, e, f, g, h, i] = transform;
    const double w = g * point.x + h * point.y + i;
    const ImagePoint result{(a * point.x + b * point.y + c) / w, (d * point.x + e * point.y + f) / w};
    if (!std::isfinite(result.x) || !std::isfinite(result.y)) {
        throw std::invalid_argument("point does not have a finite image coordinate");
    }
    return result;
}

RectifiedText ImagePreprocessor::rectify_text(const RgbImage &source, const TextQuad &quad) const {
    if (source.width <= 0 || source.height <= 0 || source.pixels.size() % 3 != 0 ||
        source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height)) {
        throw std::invalid_argument("invalid RGB source image");
    }
    return rectify_text(source.pixels.data(), source.width, source.height, quad);
}

RectifiedText ImagePreprocessor::rectify_text(const unsigned char *rgb, int source_width, int source_height,
                                              const TextQuad &quad) const {
    if (!rgb || source_width <= 0 || source_height <= 0) {
        throw std::invalid_argument("invalid RGB source image");
    }
    validate_quad(quad, source_width, source_height);
    const auto &[tl, tr, br, bl] = quad;
    const int width = edge_size(tl, tr, bl, br);
    const int height = edge_size(tl, bl, tr, br);
    const auto crop_to_source = rectangle_to_quad(quad, width, height);
    const auto source_to_crop = invert_image_transform(crop_to_source);
    if (quad == rectangle_quad(tl.x, tl.y, br.x, br.y) &&
        tl.x == std::floor(tl.x) && tl.y == std::floor(tl.y) &&
        br.x == std::floor(br.x) && br.y == std::floor(br.y)) {
        auto crop = crop_rgb(rgb, source_width, source_height, static_cast<int>(tl.x), static_cast<int>(tl.y),
                             static_cast<int>(br.x), static_cast<int>(br.y));
        return {std::move(crop), source_to_crop, crop_to_source};
    }
    RgbImage result{width, height, {}};
    if (result.pixels.max_size() / 3 / width < static_cast<std::size_t>(height)) {
        throw std::length_error("rectified text image is too large");
    }
    result.pixels.resize(static_cast<std::size_t>(width) * height * 3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto point = transform_point(crop_to_source, {x + 0.5, y + 0.5});
            const auto offset = (static_cast<std::size_t>(y) * width + x) * 3;
            sample_rgb(rgb, source_width, source_height, point, result.pixels.data() + offset);
        }
    }
    return {std::move(result), source_to_crop, crop_to_source};
}
