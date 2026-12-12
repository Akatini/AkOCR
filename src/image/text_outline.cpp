#include "text_outline.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "gdi_plus.h"
#include "ocr/result.h"

namespace {

using Color = std::array<unsigned char, 3>;

struct Outline {
    std::array<Gdiplus::PointF, 4> points;
    Color color;
};

Color contrasting_color(const RgbImage &image, const TextQuad &quad) {
    constexpr std::array<Color, 5> palette{{
        {210, 0, 95}, {0, 59, 216}, {0, 118, 72}, {0, 235, 255}, {255, 219, 0}
    }};
    std::array<int, palette.size()> scores{};
    for (std::size_t i = 0; i < quad.size(); ++i) {
        const auto &start = quad[i];
        const auto &end = quad[(i + 1) % quad.size()];
        for (const double fraction : {0.1, 0.3, 0.5, 0.7, 0.9}) {
            const auto x = static_cast<int>(std::clamp(start.x + (end.x - start.x) * fraction, 0.0, image.width - 1.0));
            const auto y = static_cast<int>(std::clamp(start.y + (end.y - start.y) * fraction, 0.0, image.height - 1.0));
            const auto offset = (static_cast<std::size_t>(y) * image.width + x) * 3;
            for (std::size_t color = 0; color < palette.size(); ++color) {
                for (std::size_t channel = 0; channel < 3; ++channel) {
                    const int difference = palette[color][channel] - image.pixels[offset + channel];
                    scores[color] += difference * difference;
                }
            }
        }
    }
    return palette[std::max_element(scores.begin(), scores.end()) - scores.begin()];
}

void draw_outline(Gdiplus::Graphics &graphics, const Outline &outline, const Color &color, float width) {
    Gdiplus::Pen pen(Gdiplus::Color(color[0], color[1], color[2]), width);
    gdi_plus::check(pen.SetLineJoin(Gdiplus::LineJoinRound), "cannot set outline join");
    gdi_plus::check(graphics.DrawPolygon(&pen, outline.points.data(), static_cast<INT>(outline.points.size())),
                    "cannot draw text outline");
}

} // namespace

RgbImage draw_text_outlines(const RgbImage &source, const OcrResult &recognition,
                            const ImageTextOutlineStyle &style) {
    if (source.width <= 0 || source.height <= 0 || source.pixels.size() % 3 != 0 ||
        source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height)) {
        throw std::invalid_argument("invalid RGB source image");
    }
    if (source.width != recognition.page.image_width || source.height != recognition.page.image_height) {
        throw std::invalid_argument("image dimensions do not match the OCR result");
    }
    if (style.thickness < 0) {
        throw std::invalid_argument("outline thickness must be nonnegative");
    }
    if (source.width > (std::numeric_limits<int>::max() - 3) / 3) {
        throw std::length_error("image is too wide for outline rendering");
    }

    std::vector<Outline> outlines;
    for (const auto &line : recognition.text_lines) {
        for (const auto &fragment : line.fragments) {
            if (!fragment.geometry) {
                continue;
            }
            const auto &geometry = *fragment.geometry;
            const auto &box = geometry.bounds;
            if (box.left >= box.right || box.top >= box.bottom) {
                continue;
            }
            const auto quad = geometry.polygon.value_or(rectangle_quad(box.left, box.top, box.right, box.bottom));
            if (!std::all_of(quad.begin(), quad.end(), [](ImagePoint point) {
                    return std::isfinite(point.x) && std::isfinite(point.y);
                })) {
                continue;
            }
            Outline outline;
            outline.color = style.color ? *style.color : contrasting_color(source, quad);
            for (std::size_t i = 0; i < quad.size(); ++i) {
                outline.points[i] = {static_cast<float>(quad[i].x), static_cast<float>(quad[i].y)};
            }
            outlines.push_back(outline);
        }
    }
    if (outlines.empty()) {
        return source;
    }

    const int stride = (source.width * 3 + 3) & ~3;
    std::vector<unsigned char> bgr(static_cast<std::size_t>(stride) * source.height);
    auto output = source;
    const auto swap_channels = [&](bool to_bitmap) {
        for (int y = 0; y < source.height; ++y) {
            const auto rgb_row = static_cast<std::size_t>(y) * source.width * 3;
            const auto bgr_row = static_cast<std::size_t>(y) * stride;
            const auto *from = to_bitmap ? source.pixels.data() + rgb_row : bgr.data() + bgr_row;
            auto *to = to_bitmap ? bgr.data() + bgr_row : output.pixels.data() + rgb_row;
            for (int x = 0; x < source.width; ++x, from += 3, to += 3) {
                to[0] = from[2];
                to[1] = from[1];
                to[2] = from[0];
            }
        }
    };
    swap_channels(true);
    {
        const gdi_plus::Session session;
        Gdiplus::Bitmap bitmap(source.width, source.height, stride, PixelFormat24bppRGB, bgr.data());
        gdi_plus::check(bitmap.GetLastStatus(), "cannot prepare outline bitmap");
        Gdiplus::Graphics graphics(&bitmap);
        gdi_plus::check(graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias), "cannot smooth outlines");
        const float width = static_cast<float>(style.thickness != 0 ? style.thickness
            : std::clamp(std::min(source.width, source.height) / 240, 2, 6));
        if (!style.color) {
            for (const auto &outline : outlines) {
                const auto &c = outline.color;
                const unsigned char edge = 77 * c[0] + 150 * c[1] + 29 * c[2] >= 128 * 256 ? 0 : 255;
                draw_outline(graphics, outline, {edge, edge, edge}, width + 2);
            }
        }
        for (const auto &outline : outlines) {
            draw_outline(graphics, outline, outline.color, width);
        }
    }
    swap_channels(false);
    return output;
}
