#include "text_baseline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>

#include "image_preprocessor.h"
#include "ocr/result.h"

namespace {

using Color = std::array<int, 3>;

Color pixel_at(const RgbImage &image, int x, int y) {
    const auto offset = (static_cast<std::size_t>(y) * image.width + x) * 3;
    return {image.pixels[offset], image.pixels[offset + 1], image.pixels[offset + 2]};
}

int color_distance(const Color &a, const Color &b) {
    return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
}

template <typename T>
T median(std::vector<T> &values) {
    const auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

struct InkBaseline {
    double y;
    double left;
    double right;
};

std::optional<InkBaseline> estimate_ink(const RgbImage &crop, const TextQuad &core) {
    std::array<std::vector<int>, 3> border_channels;
    const auto add_border_pixel = [&](int x, int y) {
        const auto sample = pixel_at(crop, x, y);
        for (std::size_t c = 0; c < sample.size(); ++c) {
            border_channels[c].push_back(sample[c]);
        }
    };
    for (int x = 0; x < crop.width; ++x) {
        add_border_pixel(x, 0);
        add_border_pixel(x, crop.height - 1);
    }
    for (int y = 0; y < crop.height; ++y) {
        add_border_pixel(0, y);
        add_border_pixel(crop.width - 1, y);
    }
    const Color background{median(border_channels[0]), median(border_channels[1]), median(border_channels[2])};

    const auto limits = TextBox::from_quad(core, 0);
    const int core_height = std::max(1, limits.bottom - limits.top);
    const int left = std::max(0, limits.left - core_height / 3);
    const int right = std::min(crop.width, limits.right + core_height / 3);
    const int top = std::max(0, limits.top - core_height / 3);
    const int bottom = std::min(crop.height, limits.bottom + core_height);
    std::vector<int> bottoms(crop.height, 0);
    int first_ink = right;
    int last_ink = left - 1;

    // 大多数笔画在字身底部结束，少数下伸笔画会在更靠下的行投票。
    for (int x = left; x < right; ++x) {
        int lowest = -1;
        int count = 0;
        for (int y = bottom - 1; y >= top; --y) {
            if (color_distance(pixel_at(crop, x, y), background) >= 36) {
                if (lowest < 0) {
                    lowest = y;
                }
                ++count;
            }
        }
        if (count >= 2) {
            ++bottoms[lowest];
            first_ink = std::min(first_ink, x);
            last_ink = x;
        }
    }
    const int peak_start = std::max(top, limits.bottom - core_height / 5);
    if (peak_start >= bottom || last_ink < first_ink) {
        return {};
    }
    int peak = peak_start;
    for (int y = peak_start + 1; y < bottom; ++y) {
        if (bottoms[y] > bottoms[peak]) {
            peak = y;
        }
    }
    if (bottoms[peak] < std::max(2, (last_ink - first_ink + 1) / 16) || peak == bottom - 1) {
        return {};
    }
    return InkBaseline{peak + 1.0, static_cast<double>(first_ink), last_ink + 1.0};
}

double dot(ImagePoint a, ImagePoint b) {
    return a.x * b.x + a.y * b.y;
}

ImagePoint subtract(ImagePoint a, ImagePoint b) {
    return {a.x - b.x, a.y - b.y};
}

struct FragmentBaseline {
    TextBaseline baseline;
    double height;
    TextBaselineFragment source;
};

std::optional<FragmentBaseline> estimate_fragment(const RgbImage &source, const OcrTextFragment &fragment,
                                                   TextBaselineFragment ref) {
    if (!fragment.geometry) {
        return {};
    }
    const auto &geometry = *fragment.geometry;
    const auto &bounds = geometry.bounds;
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom) {
        return {};
    }
    const auto core = geometry.polygon.value_or(rectangle_quad(bounds.left, bounds.top, bounds.right, bounds.bottom));
    if (!std::all_of(core.begin(), core.end(), [&](ImagePoint point) {
        return point.x >= 0 && point.x <= source.width && point.y >= 0 && point.y <= source.height;
    })) {
        return {};
    }
    const double height = (std::hypot(core[3].x - core[0].x, core[3].y - core[0].y) +
                           std::hypot(core[2].x - core[1].x, core[2].y - core[1].y)) / 2;
    const double width = std::hypot(core[2].x - core[3].x, core[2].y - core[3].y);
    if (!std::isfinite(height) || !std::isfinite(width) || height < 1 || width < 1) {
        return {};
    }
    const FragmentBaseline fallback{{core[3], core[2], ref.line_index, false}, height, ref};
    auto outer = core;
    for (std::size_t side = 0; side < 2; ++side) {
        const std::size_t bottom = 3 - side;
        const auto down = subtract(core[bottom], core[side]);
        outer[side] = {core[side].x - 0.7 * down.x, core[side].y - 0.7 * down.y};
        outer[bottom] = {core[bottom].x + 0.9 * down.x, core[bottom].y + 0.9 * down.y};
    }
    for (auto &point : outer) {
        point.x = std::clamp(point.x, 0.0, static_cast<double>(source.width));
        point.y = std::clamp(point.y, 0.0, static_cast<double>(source.height));
    }
    try {
        const ImagePreprocessor preprocessor;
        const auto rectified = preprocessor.rectify_text(source.pixels.data(), source.width, source.height, outer);
        auto local_core = core;
        for (auto &point : local_core) {
            point = transform_point(rectified.source_to_crop, point);
        }
        if (const auto ink = estimate_ink(rectified.image, local_core)) {
            return FragmentBaseline{{transform_point(rectified.crop_to_source, {ink->left, ink->y}),
                                      transform_point(rectified.crop_to_source, {ink->right, ink->y}),
                                      ref.line_index, true}, height, ref};
        }
    } catch (const std::invalid_argument &) {
        // 四边形裁到图像边界后可能退化，仍可使用原始框的下边作为参考。
    }
    return fallback;
}

ImagePoint direction(const TextBaseline &baseline) {
    const auto d = subtract(baseline.end, baseline.start);
    const auto length = std::hypot(d.x, d.y);
    return {d.x / length, d.y / length};
}

bool same_line(const FragmentBaseline &previous, const FragmentBaseline &next) {
    const auto &a = previous.baseline;
    const auto &b = next.baseline;
    const auto axis = direction(a);
    const ImagePoint normal{-axis.y, axis.x};
    const auto from_start = subtract(b.start, a.start);
    const auto gap = std::max(dot(subtract(b.start, a.end), axis), dot(subtract(a.start, b.end), axis));
    const auto line_height = std::max(previous.height, next.height);
    // 基线方向相近且行内间隔合理，跨栏空白或不同方向的文字各自保留。
    return dot(axis, direction(b)) >= 0.98 &&
           std::abs(dot(from_start, normal)) <= 0.55 * line_height &&
           gap <= 3.5 * line_height &&
           (a.line_index == b.line_index || std::abs(axis.y) >= 0.087);
}

TextBaseline combine_line(const std::vector<FragmentBaseline> &fragments) {
    if (fragments.size() == 1) {
        auto result = fragments.front().baseline;
        result.fragments.push_back(fragments.front().source);
        return result;
    }
    const auto length = [](const FragmentBaseline &fragment) {
        const auto delta = subtract(fragment.baseline.end, fragment.baseline.start);
        return dot(delta, delta);
    };
    const auto longest = std::max_element(fragments.begin(), fragments.end(), [&](const auto &a, const auto &b) {
        return length(a) < length(b);
    });
    const auto axis = direction(longest->baseline);
    const ImagePoint normal{-axis.y, axis.x};
    double start = dot(longest->baseline.start, axis);
    double end = dot(longest->baseline.end, axis);
    std::vector<double> offsets;
    std::vector<double> ink_offsets;
    for (const auto &fragment : fragments) {
        const auto &baseline = fragment.baseline;
        start = std::min(start, dot(baseline.start, axis));
        end = std::max(end, dot(baseline.end, axis));
        const auto offset = (dot(baseline.start, normal) + dot(baseline.end, normal)) / 2;
        offsets.push_back(offset);
        if (baseline.estimated_from_pixels) {
            ink_offsets.push_back(offset);
        }
    }
    const auto offset = median(ink_offsets.empty() ? offsets : ink_offsets);
    const auto on_line = [&](double position) {
        return ImagePoint{position * axis.x + offset * normal.x, position * axis.y + offset * normal.y};
    };
    TextBaseline result{on_line(start), on_line(end), fragments.front().baseline.line_index, !ink_offsets.empty()};
    std::vector<const FragmentBaseline *> ordered;
    for (const auto &fragment : fragments) {
        ordered.push_back(&fragment);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [&](const auto *a, const auto *b) {
        return dot(a->baseline.start, axis) < dot(b->baseline.start, axis);
    });
    for (const auto *fragment : ordered) {
        result.fragments.push_back(fragment->source);
    }
    return result;
}

} // namespace

std::vector<TextBaseline> estimate_text_baselines(const RgbImage &source, const OcrResult &recognition) {
    if (source.width <= 0 || source.height <= 0 || source.pixels.size() % 3 != 0 ||
        source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height) ||
        source.width != recognition.page.image_width || source.height != recognition.page.image_height) {
        throw std::invalid_argument("image dimensions do not match the OCR result");
    }
    std::vector<std::vector<FragmentBaseline>> groups;
    for (std::size_t index = 0; index < recognition.text_lines.size(); ++index) {
        const auto &fragments = recognition.text_lines[index].fragments;
        for (std::size_t fragment_index = 0; fragment_index < fragments.size(); ++fragment_index) {
            if (const auto baseline = estimate_fragment(source, fragments[fragment_index], {index, fragment_index})) {
                const auto group = std::find_if(groups.begin(), groups.end(), [&](const auto &candidate) {
                    return std::any_of(candidate.begin(), candidate.end(), [&](const auto &neighbor) {
                        return same_line(neighbor, *baseline);
                    });
                });
                if (group == groups.end()) {
                    groups.push_back({*baseline});
                } else {
                    group->push_back(*baseline);
                }
            }
        }
    }
    std::vector<TextBaseline> baselines;
    baselines.reserve(groups.size());
    for (const auto &group : groups) {
        baselines.push_back(combine_line(group));
    }
    return baselines;
}
