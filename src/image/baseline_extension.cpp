#include "baseline_extension.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>

#include "ocr/result.h"

namespace {

struct Frame {
    ImagePoint origin;
    ImagePoint axis;

    ImagePoint local(ImagePoint point) const {
        const double dx = point.x - origin.x;
        const double dy = point.y - origin.y;
        return {dx * axis.x + dy * axis.y, dy * axis.x - dx * axis.y};
    }

    ImagePoint image(double x, double y) const {
        return {origin.x + x * axis.x - y * axis.y, origin.y + x * axis.y + y * axis.x};
    }
};

using Color = std::array<int, 3>;

std::optional<Color> sample(const RgbImage &source, ImagePoint point) {
    if (!(point.x >= 0 && point.y >= 0 && point.x < source.width && point.y < source.height)) {
        return {};
    }
    const auto offset = (static_cast<std::size_t>(point.y) * source.width +
                         static_cast<std::size_t>(point.x)) * 3;
    return Color{source.pixels[offset], source.pixels[offset + 1], source.pixels[offset + 2]};
}

} // namespace

BaselineExtension extend_text_baselines(const RgbImage &source, const OcrResult &recognition,
                                        const std::vector<TextBaseline> &paragraph, std::size_t extra_lines) {
    if (source.width <= 0 || source.height <= 0 || source.width != recognition.page.image_width ||
        source.height != recognition.page.image_height ||
        source.pixels.size() % 3 != 0 || source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height)) {
        throw std::invalid_argument("image dimensions do not match the OCR result");
    }
    if (paragraph.size() < 2 || extra_lines == 0) {
        return {};
    }
    const auto &first = paragraph.front();
    const double dx = first.end.x - first.start.x;
    const double dy = first.end.y - first.start.y;
    const double length = std::hypot(dx, dy);
    if (!std::isfinite(length) || length < 1) {
        return {};
    }
    const Frame frame{first.start, {dx / length, dy / length}};
    double left = 0;
    double right = length;
    double ascent = 0;
    double descent = 0;
    double last_y = 0;
    std::vector<double> gaps;
    for (const auto &baseline : paragraph) {
        const auto start = frame.local(baseline.start);
        const auto end = frame.local(baseline.end);
        const double span = end.x - start.x;
        const double y = (start.y + end.y) / 2;
        if (!(span >= 1 && std::abs(end.y - start.y) <= 0.08 * span) || baseline.fragments.empty()) {
            return {};
        }
        if (&baseline != &first) {
            if (!(y > last_y)) {
                return {};
            }
            gaps.push_back(y - last_y);
        }
        last_y = y;
        for (const auto &ref : baseline.fragments) {
            const auto &fragment = recognition.text_lines.at(ref.line_index).fragments.at(ref.fragment_index);
            if (!fragment.geometry) {
                return {};
            }
            const auto &geometry = *fragment.geometry;
            const auto &box = geometry.bounds;
            const auto quad = geometry.polygon.value_or(rectangle_quad(box.left, box.top, box.right, box.bottom));
            for (const auto point : quad) {
                const auto local = frame.local(point);
                left = std::min(left, local.x);
                right = std::max(right, local.x);
                ascent = std::max(ascent, y - local.y);
                descent = std::max(descent, local.y - y);
            }
        }
    }
    descent = std::max(descent, ascent * 0.3) + 2;
    const auto median = gaps.begin() + gaps.size() / 2;
    std::nth_element(gaps.begin(), median, gaps.end());
    const double pitch = *median;
    if (ascent < 1 || pitch < ascent + descent) {
        return {};
    }

    // Include the line's lower margin when sampling densely drawn glyphs.
    std::map<Color, std::size_t> colors;
    std::size_t samples = 0;
    const double scan_start = std::ceil(last_y + descent);
    for (double y = last_y - ascent; y < scan_start; y += 2) {
        for (double x = left; x <= right; x += 2) {
            if (const auto pixel = sample(source, frame.image(x, y))) {
                ++colors[*pixel];
                ++samples;
            }
        }
    }
    const auto mode = std::max_element(colors.begin(), colors.end(),
        [](const auto &a, const auto &b) { return a.second < b.second; });
    if (mode == colors.end() || mode->second < 0.6 * samples) {
        return {};
    }
    const Color background = mode->first;
    double bottom = scan_start;
    const auto clear_row = [&](double y) {
        for (double x = left; x <= right; x += 0.5) {
            const auto pixel = sample(source, frame.image(x, y));
            if (!pixel || std::max({std::abs((*pixel)[0] - background[0]), std::abs((*pixel)[1] - background[1]),
                                    std::abs((*pixel)[2] - background[2])}) > 20) {
                return false;
            }
        }
        return sample(source, frame.image(right, y)).has_value();
    };
    while (clear_row(bottom)) {
        bottom += 0.5;
    }
    // Leave a small gap at the first obstacle.
    bottom -= 2;
    BaselineExtension result;
    if (bottom > scan_start) {
        result.available_area = TextQuad{frame.image(left, scan_start), frame.image(right, scan_start),
                                         frame.image(right, bottom), frame.image(left, bottom)};
    }
    for (std::size_t index = 0; index < extra_lines; ++index) {
        const double y = last_y + pitch * static_cast<double>(index + 1);
        if (y - ascent < scan_start || y + descent > bottom) {
            break;
        }
        result.added.push_back({frame.image(left, y), frame.image(right, y), paragraph.back().line_index, false});
    }
    return result;
}
