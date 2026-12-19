#include "image_text_editor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

#include "gdi_plus.h"
#include "image_preprocessor.h"
#include "ocr/result.h"
#include "text_baseline.h"

namespace {

using Color = std::array<int, 3>;

struct Pixel {
    std::size_t offset;
    ImagePoint local;
};

std::vector<Pixel> region_pixels(const RgbImage &source, const OcrCropGeometry &crop, double margin) {
    const auto source_to_crop = invert_image_transform(crop.crop_to_source);
    auto corners = rectangle_quad(-margin, -margin, crop.width + margin, crop.height + margin);
    for (auto &point : corners) {
        point = transform_point(crop.crop_to_source, point);
        point.x = std::clamp(point.x, 0.0, static_cast<double>(source.width));
        point.y = std::clamp(point.y, 0.0, static_cast<double>(source.height));
    }
    const auto bounds = TextBox::from_quad(corners, 0);
    std::vector<Pixel> pixels;
    for (int y = bounds.top; y < bounds.bottom; ++y) {
        for (int x = bounds.left; x < bounds.right; ++x) {
            const auto local = transform_point(source_to_crop, {x + 0.5, y + 0.5});
            if (local.x >= -margin && local.x < crop.width + margin &&
                local.y >= -margin && local.y < crop.height + margin) {
                pixels.push_back({(static_cast<std::size_t>(y) * source.width + x) * 3, local});
            }
        }
    }
    return pixels;
}

Color color_at(const RgbImage &source, std::size_t offset) {
    return {source.pixels[offset], source.pixels[offset + 1], source.pixels[offset + 2]};
}

int color_distance(const Color &a, const Color &b) {
    return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
}

struct ColorMode {
    Color color{};
    std::size_t count = 0;
    std::unordered_map<unsigned, std::size_t> histogram;

    void add(Color sample) {
        const unsigned key = (sample[0] << 16) | (sample[1] << 8) | sample[2];
        const auto frequency = ++histogram[key];
        if (frequency > count) {
            count = frequency;
            color = sample;
        }
    }
};

double ink_opacity(Color pixel, Color background, Color ink, bool resampled_edges = false) {
    int dot = 0;
    int norm = 0;
    for (std::size_t c = 0; c < ink.size(); ++c) {
        const int delta = ink[c] - background[c];
        dot += (pixel[c] - background[c]) * delta;
        norm += delta * delta;
    }
    const double projected = static_cast<double>(dot) / norm;
    const double alpha = std::clamp(projected, 0.0, 1.0);
    const double expected = resampled_edges ? projected : alpha;
    for (std::size_t c = 0; c < ink.size(); ++c) {
        if (std::abs(pixel[c] - (background[c] + expected * (ink[c] - background[c]))) >
            (resampled_edges ? 12.0 : 8.0)) {
            return 0.0;
        }
    }
    return alpha;
}

std::wstring to_utf16(std::string_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        text.find_first_of("\r\n\0", 0, 3) != std::string_view::npos) {
        throw std::invalid_argument("image text editor requires one nonempty line");
    }
    const auto size = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (length == 0) {
        throw std::invalid_argument("invalid UTF-8 image text");
    }
    std::wstring converted(length, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, converted.data(), length) != length) {
        throw std::invalid_argument("cannot convert image text to UTF-16");
    }
    return converted;
}

Gdiplus::RectF make_glyphs(Gdiplus::GraphicsPath &path, std::wstring_view text,
                           const Gdiplus::FontFamily &font, INT style) {
    Gdiplus::RectF bounds;
    const Gdiplus::StringFormat format(Gdiplus::StringFormatFlagsNoFitBlackBox | Gdiplus::StringFormatFlagsNoClip);
    gdi_plus::check(path.AddString(text.data(), static_cast<int>(text.size()), &font, style, 100.0f,
                   Gdiplus::PointF(0, 0), &format), "cannot outline image text");
    gdi_plus::check(path.GetBounds(&bounds), "cannot measure image text");
    if (bounds.Width <= 0 || bounds.Height <= 0) {
        throw std::invalid_argument("image text has no visible glyphs");
    }
    return bounds;
}

Gdiplus::RectF make_glyphs(Gdiplus::GraphicsPath &path, std::string_view text,
                           const Gdiplus::FontFamily &font, INT style) {
    return make_glyphs(path, to_utf16(text), font, style);
}

struct GlyphMask {
    double left;
    double top;
    int width;
    int height;
    std::vector<unsigned char> alpha;

    double sample(ImagePoint point) const {
        const double x = point.x - left - 0.5;
        const double y = point.y - top - 0.5;
        if (x <= -1 || y <= -1 || x >= width || y >= height) {
            return 0;
        }
        const int ix = static_cast<int>(std::floor(x));
        const int iy = static_cast<int>(std::floor(y));
        const double wx = x - ix;
        const double wy = y - iy;
        const auto pixel = [&](int sx, int sy) -> double {
            return sx < 0 || sy < 0 || sx >= width || sy >= height
                ? 0 : alpha[static_cast<std::size_t>(sy) * width + sx];
        };
        return ((1 - wy) * ((1 - wx) * pixel(ix, iy) + wx * pixel(ix + 1, iy)) +
                wy * ((1 - wx) * pixel(ix, iy + 1) + wx * pixel(ix + 1, iy + 1))) / 255;
    }
};

GlyphMask render_glyphs(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &glyph,
                        double left, double top, double scale) {
    constexpr int padding = 2;
    GlyphMask mask{left - padding, top - padding,
                   static_cast<int>(std::ceil(glyph.Width * scale)) + 2 * padding,
                   static_cast<int>(std::ceil(glyph.Height * scale)) + 2 * padding, {}};
    const auto s = static_cast<Gdiplus::REAL>(scale);
    Gdiplus::Matrix place(s, 0, 0, s, padding - glyph.X * s, padding - glyph.Y * s);
    gdi_plus::check(path.Transform(&place), "cannot position image text");

    Gdiplus::Bitmap bitmap(mask.width, mask.height, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics graphics(&bitmap);
        gdi_plus::check(graphics.Clear(Gdiplus::Color(0, 0, 0, 0)), "cannot clear glyph mask");
        gdi_plus::check(graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias), "cannot smooth glyph mask");
        const Gdiplus::SolidBrush brush(Gdiplus::Color(255, 255, 255, 255));
        gdi_plus::check(graphics.FillPath(&brush, &path), "cannot render glyph mask");
    }
    mask.alpha.resize(static_cast<std::size_t>(mask.width) * mask.height);
    const Gdiplus::Rect rect(0, 0, mask.width, mask.height);
    Gdiplus::BitmapData bits{};
    gdi_plus::check(bitmap.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bits),
                    "cannot read glyph mask");
    for (int y = 0; y < mask.height; ++y) {
        const auto *row = static_cast<const unsigned char *>(bits.Scan0) + static_cast<std::ptrdiff_t>(y) * bits.Stride;
        for (int x = 0; x < mask.width; ++x) {
            mask.alpha[static_cast<std::size_t>(y) * mask.width + x] = row[x * 4 + 3];
        }
    }
    gdi_plus::check(bitmap.UnlockBits(&bits), "cannot release glyph mask");
    return mask;
}

struct BaselinePosition {
    double y;
    double left;
};

GlyphMask render_text(std::string_view original, std::string_view replacement, const ImageTextStyle &style,
                      double left, double top, double width, double height) {
    const gdi_plus::Session session;
    const Gdiplus::FontFamily font(style.font_family.c_str());
    gdi_plus::check(font.GetLastStatus(), "cannot open image text font");
    const INT font_style = style.bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
    Gdiplus::GraphicsPath old_path;
    const auto old_glyph = make_glyphs(old_path, original, font, font_style);
    Gdiplus::GraphicsPath path;
    const auto glyph = make_glyphs(path, replacement, font, font_style);
    const double scale = height / old_glyph.Height;
    if (glyph.Width * scale > width + std::max(2.0, width * 0.05)) {
        throw std::invalid_argument("replacement text is too wide at the original glyph height");
    }
    return render_glyphs(path, glyph, left, top + (glyph.Y - old_glyph.Y) * scale, scale);
}

void validate_source(const RgbImage &source) {
    if (source.width <= 0 || source.height <= 0 || source.pixels.size() % 3 != 0 ||
        source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height)) {
        throw std::invalid_argument("invalid RGB source image");
    }
}

struct InkRegion {
    std::vector<Pixel> pixels;
    Color background;
    Color ink;
    std::optional<Color> secondary_ink;
    std::vector<unsigned char> erase_mask;
    double left;
    double top;
    double right;
    double bottom;
};

std::vector<unsigned char> grow_ink_mask(const RgbImage &source, const OcrRect &bounds,
                                         const std::vector<Pixel> &pixels, const Color &background,
                                         const std::vector<OcrRect> &seeds) {
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    const auto index_of = [&](const Pixel &pixel) {
        const auto index = pixel.offset / 3;
        const auto x = static_cast<int>(index % source.width) - bounds.left;
        const auto y = static_cast<int>(index / source.width) - bounds.top;
        return static_cast<std::size_t>(y) * width + x;
    };
    // A connected stroke may have independent RGB coverage at its antialiased edge.
    constexpr unsigned char candidate = 1;
    constexpr unsigned char selected = 2;
    std::vector<unsigned char> mask(static_cast<std::size_t>(width) * height);
    std::vector<std::size_t> pending;
    for (const auto &pixel : pixels) {
        const auto distance = color_distance(color_at(source, pixel.offset), background);
        if (distance <= 1) {
            continue;
        }
        const auto index = index_of(pixel);
        mask[index] = candidate;
        if (distance >= 24 && std::any_of(seeds.begin(), seeds.end(), [&](const auto &box) {
            return pixel.local.x >= box.left && pixel.local.x < box.right &&
                   pixel.local.y >= box.top && pixel.local.y < box.bottom;
        })) {
            mask[index] = selected;
            pending.push_back(index);
        }
    }
    for (std::size_t i = 0; i < pending.size(); ++i) {
        const auto index = pending[i];
        const int x = static_cast<int>(index % width);
        const int y = static_cast<int>(index / width);
        for (int next_y = std::max(0, y - 1); next_y <= std::min(height - 1, y + 1); ++next_y) {
            for (int next_x = std::max(0, x - 1); next_x <= std::min(width - 1, x + 1); ++next_x) {
                const auto neighbor = static_cast<std::size_t>(next_y) * width + next_x;
                if (mask[neighbor] == candidate) {
                    mask[neighbor] = selected;
                    pending.push_back(neighbor);
                }
            }
        }
    }
    std::vector<unsigned char> result;
    result.reserve(pixels.size());
    for (const auto &pixel : pixels) {
        result.push_back(mask[index_of(pixel)] == selected);
    }
    return result;
}

InkRegion read_ink(const RgbImage &source, const OcrCropGeometry &crop, bool on_baseline,
                   const std::vector<OcrRect> &seeds = {}) {
    auto pixels = region_pixels(source, crop, on_baseline ? 0 : std::max(6.0, crop.height / 3.0));
    ColorMode background;
    for (const auto &pixel : pixels) {
        background.add(color_at(source, pixel.offset));
    }
    if (pixels.empty() || background.count < pixels.size() / 3) {
        throw std::invalid_argument("image text editor requires a solid background");
    }

    ColorMode ink;
    for (const auto &pixel : pixels) {
        const auto sample = color_at(source, pixel.offset);
        if (pixel.local.x >= 0 && pixel.local.y >= 0 && pixel.local.x < crop.width && pixel.local.y < crop.height &&
            color_distance(sample, background.color) >= 32) {
            ink.add(sample);
        }
    }
    if (ink.count == 0) {
        throw std::invalid_argument("cannot estimate the original text color");
    }
    std::vector<unsigned char> erase_mask;
    if (!seeds.empty() && background.count >= 0.6 * pixels.size()) {
        erase_mask = grow_ink_mask(source, crop.bounds, pixels, background.color, seeds);
        if (std::none_of(erase_mask.begin(), erase_mask.end(), [](auto value) { return value != 0; })) {
            erase_mask.clear();
        }
    }
    ColorMode secondary;
    if (on_baseline && erase_mask.empty()) {
        for (const auto &pixel : pixels) {
            const auto sample = color_at(source, pixel.offset);
            if (ink_opacity(sample, background.color, ink.color, true) == 0 &&
                color_distance(sample, background.color) >= 32) {
                secondary.add(sample);
            }
        }
    }

    if (!erase_mask.empty()) {
        // Subpixel antialiasing can make a pale fringe more frequent than the solid stroke.
        std::vector<Color> stroke_samples;
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (erase_mask[i]) {
                stroke_samples.push_back(color_at(source, pixels[i].offset));
            }
        }
        const auto luminance = [](const Color &color) { return 77 * color[0] + 150 * color[1] + 29 * color[2]; };
        const int background_luminance = luminance(background.color);
        const auto strong = stroke_samples.end() - 1 - stroke_samples.size() / 20;
        std::nth_element(stroke_samples.begin(), strong, stroke_samples.end(), [&](const auto &a, const auto &b) {
            return std::abs(luminance(a) - background_luminance) < std::abs(luminance(b) - background_luminance);
        });
        ink.color = *strong;
    }

    double left = std::numeric_limits<double>::infinity();
    double top = left;
    double right = -left;
    double bottom = -left;
    for (std::size_t index = 0; index < pixels.size(); ++index) {
        const auto &pixel = pixels[index];
        const auto sample = color_at(source, pixel.offset);
        const bool visible = erase_mask.empty() ? ink_opacity(sample, background.color, ink.color, on_baseline) >= 0.5
            : erase_mask[index] && color_distance(sample, background.color) >= 0.5 * color_distance(ink.color, background.color);
        if (visible) {
            left = std::min(left, pixel.local.x - 0.5);
            top = std::min(top, pixel.local.y - 0.5);
            right = std::max(right, pixel.local.x + 0.5);
            bottom = std::max(bottom, pixel.local.y + 0.5);
        }
    }
    if (!(right > left && bottom > top)) {
        throw std::invalid_argument("cannot find original glyph bounds");
    }
    return {std::move(pixels), background.color, ink.color,
            secondary.count >= 4 ? std::optional<Color>(secondary.color) : std::nullopt,
            std::move(erase_mask), left, top, right, bottom};
}

struct Change {
    std::size_t offset;
    Color color;
};

bool collect_changes(const RgbImage &source, const RgbImage &output, const InkRegion &region,
                     const GlyphMask *mask, bool on_baseline, std::vector<Change> &changes) {
    bool painted = false;
    for (std::size_t index = 0; index < region.pixels.size(); ++index) {
        const auto &pixel = region.pixels[index];
        const auto original = color_at(source, pixel.offset);
        const double new_alpha = mask ? mask->sample(pixel.local) : 0;
        const bool erase = !region.erase_mask.empty() ? region.erase_mask[index] != 0
            : ink_opacity(original, region.background, region.ink, on_baseline) > 0.01 ||
              (region.secondary_ink && ink_opacity(original, region.background, *region.secondary_ink, true) > 0.01);
        if (!erase && new_alpha == 0) {
            continue;
        }
        const auto base = erase ? region.background : original;
        auto edited = base;
        for (std::size_t c = 0; c < region.ink.size(); ++c) {
            edited[c] = static_cast<int>(std::lround(edited[c] + new_alpha * (region.ink[c] - edited[c])));
        }
        painted |= edited != base;
        if (edited == original) {
            continue;
        }
        const auto previous = color_at(output, pixel.offset);
        if (previous != original && previous != edited) {
            throw std::invalid_argument("replacement overlaps a previous edit");
        }
        changes.push_back({pixel.offset, edited});
    }
    return painted;
}

void apply_changes(RgbImage &output, const std::vector<Change> &changes) {
    for (const auto &change : changes) {
        for (std::size_t c = 0; c < change.color.size(); ++c) {
            output.pixels[change.offset + c] = static_cast<unsigned char>(change.color[c]);
        }
    }
}

void apply_replacement(const RgbImage &source, RgbImage &output, const OcrTextFragment &fragment,
                       std::string_view replacement, const ImageTextStyle &style) {
    if (!fragment.geometry || !fragment.crop || fragment.crop->width <= 0 || fragment.crop->height <= 0) {
        throw std::invalid_argument("image text editor requires a positioned OCR fragment with a crop transform");
    }
    const auto region = read_ink(source, *fragment.crop, false);
    const auto mask = render_text(fragment.text, replacement, style, region.left, region.top,
                                  region.right - region.left, region.bottom - region.top);
    std::vector<Change> changes;
    collect_changes(source, output, region, &mask, false, changes);
    apply_changes(output, changes);
}

struct BaselineArea {
    OcrCropGeometry crop;
    BaselinePosition position;
    std::string original;
    std::vector<OcrRect> ink_seeds;
    std::optional<int> content_left;
};

bool separated_from_rectangle(const TextQuad &quad, const TextQuad &rectangle) {
    // The rectangle's axes are checked by the bounds test. Check the quad's edge normals as well.
    for (std::size_t index = 0; index < quad.size(); ++index) {
        const auto &start = quad[index];
        const auto &end = quad[(index + 1) % quad.size()];
        const auto project = [&](ImagePoint point) {
            return point.y * (end.x - start.x) - point.x * (end.y - start.y);
        };
        const auto less = [&](ImagePoint a, ImagePoint b) { return project(a) < project(b); };
        const auto [quad_min, quad_max] = std::minmax_element(quad.begin(), quad.end(), less);
        const auto [rect_min, rect_max] = std::minmax_element(rectangle.begin(), rectangle.end(), less);
        if (less(*quad_max, *rect_min) || less(*rect_max, *quad_min)) {
            return true;
        }
    }
    return false;
}

BaselineArea make_baseline_area(const RgbImage &source, const OcrResult &recognition, const TextBaseline &baseline,
                                std::optional<int> content_left) {
    const double dx = baseline.end.x - baseline.start.x;
    const double dy = baseline.end.y - baseline.start.y;
    const double length = std::hypot(dx, dy);
    if (!std::isfinite(length) || length < 1 || baseline.fragments.empty()) {
        throw std::invalid_argument("invalid text baseline");
    }
    const double vx = dx / length;
    const double vy = dy / length;
    const ImageTransform axis_to_source{vx, -vy, baseline.start.x, vy, vx, baseline.start.y, 0, 0, 1};
    const auto source_to_axis = invert_image_transform(axis_to_source);
    const auto project = [&](const OcrGeometry &geometry) {
        const auto &bounds = geometry.bounds;
        auto quad = geometry.polygon.value_or(rectangle_quad(bounds.left, bounds.top, bounds.right, bounds.bottom));
        for (auto &point : quad) {
            point = transform_point(source_to_axis, point);
        }
        return quad;
    };

    double left = 0;
    double right = length;
    double top = 0;
    double bottom = 0;
    double height = 1;
    std::string original;
    std::vector<OcrRect> ink_seeds;
    for (const auto &ref : baseline.fragments) {
        const auto &fragment = recognition.text_lines.at(ref.line_index).fragments.at(ref.fragment_index);
        if (!fragment.geometry) {
            throw std::invalid_argument("baseline fragment has no geometry");
        }
        const auto box = TextBox::from_quad(project(*fragment.geometry), 0);
        ink_seeds.push_back({box.left, box.top, box.right, box.bottom});
        left = std::min(left, static_cast<double>(box.left));
        right = std::max(right, static_cast<double>(box.right));
        top = std::min(top, static_cast<double>(box.top));
        bottom = std::max(bottom, static_cast<double>(box.bottom));
        height = std::max(height, static_cast<double>(box.bottom) - box.top);
        if (!original.empty()) {
            original += ' ';
        }
        original += fragment.text;
    }
    double core_left = std::floor(left);
    const double core_right = std::ceil(right);
    const double core_top = std::floor(top);
    const double core_bottom = std::ceil(bottom);
    left = std::floor(left - 0.65 * height);
    right = std::ceil(right + 0.65 * height);
    top = std::floor(top - 0.7 * height);
    bottom = std::ceil(bottom + 0.7 * height);
    if (content_left && vx > 0) {
        const double limit = (*content_left - baseline.start.x + std::max(vy * top, vy * bottom)) / vx;
        left = std::max(left, std::ceil(limit));
        if (left >= core_right) {
            throw std::invalid_argument("the leading marker leaves no room for text");
        }
        core_left = std::max(core_left, left);
    }
    if (vy == 0.0) {
        const auto a = transform_point(source_to_axis, {0, 0});
        const auto b = transform_point(source_to_axis, {static_cast<double>(source.width), static_cast<double>(source.height)});
        left = std::max(left, std::ceil(std::min(a.x, b.x)));
        right = std::min(right, std::floor(std::max(a.x, b.x)));
        top = std::max(top, std::ceil(std::min(a.y, b.y)));
        bottom = std::min(bottom, std::floor(std::max(a.y, b.y)));
        if (left > core_left || right < core_right || top > core_top || bottom < core_bottom) {
            throw std::invalid_argument("baseline area extends beyond the image");
        }
    }
    for (std::size_t row = 0; row < recognition.text_lines.size(); ++row) {
        const auto &fragments = recognition.text_lines[row].fragments;
        for (std::size_t index = 0; index < fragments.size(); ++index) {
            if (!fragments[index].geometry ||
                std::any_of(baseline.fragments.begin(), baseline.fragments.end(), [&](const auto &ref) {
                    return ref.line_index == row && ref.fragment_index == index;
                })) {
                continue;
            }
            const auto quad = project(*fragments[index].geometry);
            const auto box = TextBox::from_quad(quad, 0);
            if (box.left >= right || box.right <= left || box.top >= bottom || box.bottom <= top) {
                continue;
            }
            if (separated_from_rectangle(quad, rectangle_quad(left, top, right, bottom))) {
                continue;
            }
            // A nearby line can consume the extra margin without touching the text being replaced.
            if (box.top >= core_bottom) {
                bottom = std::floor((core_bottom + box.top) / 2);
            } else if (box.bottom <= core_top) {
                top = std::ceil((core_top + box.bottom) / 2);
            } else if (box.left >= core_right) {
                right = std::floor((core_right + box.left) / 2);
            } else if (box.right <= core_left) {
                left = std::ceil((core_left + box.right) / 2);
            } else {
                throw std::invalid_argument("baseline area intersects nearby text");
            }
        }
    }
    const auto origin = transform_point(axis_to_source, {left, top});
    const ImageTransform crop_to_source{vx, -vy, origin.x, vy, vx, origin.y, 0, 0, 1};
    auto polygon = rectangle_quad(left, top, right, bottom);
    for (auto &point : polygon) {
        point = transform_point(axis_to_source, point);
        if (point.x < 0 || point.x > source.width || point.y < 0 || point.y > source.height) {
            throw std::invalid_argument("baseline area extends beyond the image");
        }
    }
    const auto box = TextBox::from_quad(polygon, 0);
    const OcrRect bounds{box.left, box.top, box.right, box.bottom};
    const auto first_seed = std::min_element(ink_seeds.begin(), ink_seeds.end(),
        [](const auto &a, const auto &b) { return a.left < b.left; });
    const auto last_seed = std::max_element(ink_seeds.begin(), ink_seeds.end(),
        [](const auto &a, const auto &b) { return a.right < b.right; });
    for (auto &seed : ink_seeds) {
        const int padding = std::max(2, (seed.bottom - seed.top) / 3);
        seed.left -= static_cast<int>(left) + padding;
        seed.right -= static_cast<int>(left) - padding;
        seed.top -= static_cast<int>(top) + padding;
        seed.bottom -= static_cast<int>(top) - padding;
    }
    // A detached glyph at either end may lie outside its detection box.
    // Use the checked line margin to seed it without widening the vertical band.
    first_seed->left = 0;
    last_seed->right = static_cast<int>(right - left);
    return {{bounds, polygon, static_cast<int>(right - left), static_cast<int>(bottom - top), crop_to_source},
            {-top, content_left ? std::max(0.0, -left) : -left},
            std::move(original), std::move(ink_seeds), content_left};
}

struct LaidOutLine {
    std::wstring_view text;
    double x;
    double y;
};

std::size_t adjust_punctuation_break(std::wstring_view text, std::size_t fitted) {
    constexpr std::wstring_view closing = L",.!?;:%\u3001\u3002\uff0c\uff01\uff1f\uff1a\uff1b\uff09\u3011\u300b\u300d\u300f\u201d\u2019";
    constexpr std::wstring_view opening = L"([{\uff08\u3010\u300a\u300c\u300e\u201c\u2018";
    const auto next = text.find_first_not_of(L" ", fitted);
    if (next == std::wstring_view::npos) {
        return fitted;
    }
    const auto last = text.substr(0, fitted).find_last_not_of(L" ");
    if (last == std::wstring_view::npos) {
        return 0;
    }
    const auto latin_word_char = [](wchar_t c) {
        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
               (c >= L'0' && c <= L'9') || c == L'_' || c == L'\'';
    };
    if (next == fitted && latin_word_char(text[last]) && latin_word_char(text[next])) {
        auto word_start = fitted;
        while (word_start > 0 && latin_word_char(text[word_start - 1])) {
            --word_start;
        }
        if (word_start > 0) {
            return word_start;
        }
    }
    if (opening.find(text[last]) != std::wstring_view::npos || closing.find(text[next]) != std::wstring_view::npos) {
        std::size_t break_before = last;
        // Keep a surrogate pair together if the final visible character is outside the BMP.
        if (last > 0 && text[last] >= 0xdc00 && text[last] <= 0xdfff &&
            text[last - 1] >= 0xd800 && text[last - 1] <= 0xdbff) {
            --break_before;
        }
        return break_before;
    }
    return fitted;
}

std::wstring_view take_line(std::wstring_view &remaining, double width, double scale, Gdiplus::Graphics &graphics,
                            const Gdiplus::Font &font) {
    const Gdiplus::StringFormat format(Gdiplus::StringFormatFlagsLineLimit |
                                       Gdiplus::StringFormatFlagsNoFitBlackBox);
    const Gdiplus::RectF box(0, 0, static_cast<float>(width / scale), font.GetHeight(&graphics) + 1.0f);
    Gdiplus::RectF measured;
    INT fitted = 0;
    INT lines_filled = 0;
    gdi_plus::check(graphics.MeasureString(remaining.data(), static_cast<INT>(remaining.size()), &font, box,
                                           &format, &measured, &fitted, &lines_filled),
                    "cannot measure wrapped translation");
    if (fitted <= 0 || static_cast<std::size_t>(fitted) > remaining.size() || lines_filled != 1) {
        return {};
    }
    const auto used = adjust_punctuation_break(remaining, fitted);
    const auto line = remaining.substr(0, used);
    const auto end = line.find_last_not_of(L" ");
    if (end == std::wstring_view::npos) {
        return {};
    }
    remaining.remove_prefix(used);
    const auto start = remaining.find_first_not_of(L" ");
    remaining.remove_prefix(start == std::wstring_view::npos ? remaining.size() : start);
    return line.substr(0, end + 1);
}

std::optional<std::vector<LaidOutLine>> lay_out_paragraph(
    std::wstring_view remaining, const std::vector<BaselineArea> &areas, const std::vector<InkRegion> &regions,
    double scale, Gdiplus::Graphics &graphics, const Gdiplus::Font &measure_font,
    const Gdiplus::FontFamily &font, INT font_style, double font_baseline, bool allow_vertical_shift) {
    std::vector<LaidOutLine> lines;
    for (std::size_t row = 0; row < areas.size() && !remaining.empty(); ++row) {
        const auto &area = areas[row];
        const double left = std::min(area.position.left, regions[row].left);
        const double width = area.crop.width - left;
        auto text = remaining;
        if (row + 1 < areas.size()) {
            text = take_line(remaining, width, scale, graphics, measure_font);
            if (text.empty()) {
                return {};
            }
        } else {
            remaining = {};
        }

        Gdiplus::GraphicsPath path;
        const auto glyph = make_glyphs(path, text, font, font_style);
        const double height = glyph.Height * scale;
        const double first_y = row == 0 ? std::max(0.0, regions[row].top - 2) : 0;
        const double last_y = row + 1 == areas.size()
            ? std::min<double>(area.crop.height, regions[row].bottom + 2) : area.crop.height;
        if (glyph.Width * scale > width || height > last_y - first_y) {
            return {};
        }
        const double top = area.position.y + (glyph.Y - font_baseline) * scale;
        const double fitted_top = std::clamp(top, first_y, std::max(first_y, last_y - height));
        if (!allow_vertical_shift && top != fitted_top) {
            return {};
        }
        lines.push_back({text, left, fitted_top});
    }
    if (!remaining.empty()) {
        return {};
    }
    return lines;
}

// The shared paragraph frame keeps compacted lines inside the original ink band.
std::optional<std::vector<Change>> compact_paragraph(
    const RgbImage &source, const RgbImage &output, std::wstring_view text,
    const std::vector<BaselineArea> &areas, const std::vector<InkRegion> &regions,
    double original_scale, double font_baseline, Gdiplus::Graphics &graphics,
    const Gdiplus::Font &measure_font, const Gdiplus::FontFamily &font, INT font_style) {
    const auto &first = areas.front();
    const auto to_paragraph = invert_image_transform(first.crop.crop_to_source);
    double left = regions.front().left;
    double right = regions.front().right;
    double top = regions.front().top;
    double bottom = regions.front().bottom;
    std::vector<Change> erased;
    for (std::size_t index = 0; index < areas.size(); ++index) {
        const auto &area = areas[index];
        const auto &region = regions[index];
        const auto &a = first.crop.crop_to_source;
        const auto &b = area.crop.crop_to_source;
        if (a[0] * b[0] + a[3] * b[3] < 0.997 || region.background != regions.front().background ||
            region.erase_mask.empty()) {
            return {};
        }
        for (auto point : rectangle_quad(region.left, region.top, region.right, region.bottom)) {
            point = transform_point(to_paragraph, transform_point(area.crop.crop_to_source, point));
            left = std::min(left, point.x);
            right = std::max(right, point.x);
            top = std::min(top, point.y);
            bottom = std::max(bottom, point.y);
        }
        collect_changes(source, output, region, nullptr, true, erased);
    }
    top -= 1;
    bottom += 1;
    std::sort(erased.begin(), erased.end(), [](const auto &a, const auto &b) { return a.offset < b.offset; });
    erased.erase(std::unique(erased.begin(), erased.end(), [](const auto &a, const auto &b) {
        return a.offset == b.offset;
    }), erased.end());

    const auto &ink = regions.front().ink;
    const auto &background = regions.front().background;
    const auto try_layout = [&](double scale, double extra_width, bool shift_left)
        -> std::optional<std::vector<Change>> {
        struct Line {
            std::wstring_view text;
            double top;
            double width;
            double height;
        };
        std::vector<Line> lines;
        auto remaining = text;
        const double width = right - left + extra_width;
        double height = 0;
        double widest = 0;
        double first_baseline = 0;
        const double minimum_gap = std::max(1.0, 5.0 * scale);
        while (!remaining.empty()) {
            auto line = remaining;
            if (areas.size() == 1) {
                // Keep a one-line heading or label on one line.
                remaining = {};
            } else {
                line = take_line(remaining, width, scale, graphics, measure_font);
            }
            if (line.empty()) {
                return {};
            }
            Gdiplus::GraphicsPath path;
            const auto glyph = make_glyphs(path, line, font, font_style);
            if (lines.empty()) {
                first_baseline = (font_baseline - glyph.Y) * scale;
            } else {
                height += minimum_gap;
            }
            lines.push_back({line, height, glyph.Width * scale, glyph.Height * scale});
            widest = std::max(widest, lines.back().width);
            height += lines.back().height;
            if (widest > width || height > bottom - top) {
                return {};
            }
        }
        // Use the closest offset that keeps the whole translation inside its vertical band.
        const double y = std::clamp(first.position.y - first_baseline, top, bottom - height);
        const double x = shift_left ? std::min(left, right - widest) : left;
        auto changes = erased;
        for (const auto &line : lines) {
            Gdiplus::GraphicsPath path;
            const auto glyph = make_glyphs(path, line.text, font, font_style);
            const auto mask = render_glyphs(path, glyph, x, y + line.top, scale);
            auto polygon = rectangle_quad(x - 2, y + line.top - 2, x + line.width + 2,
                                          y + line.top + line.height + 2);
            for (auto &point : polygon) {
                point = transform_point(first.crop.crop_to_source, point);
                if (point.x < 0 || point.y < 0 || point.x > source.width || point.y > source.height) {
                    return {};
                }
            }
            const auto box = TextBox::from_quad(polygon, 0);
            bool painted = false;
            for (int py = box.top; py < box.bottom; ++py) {
                for (int px = box.left; px < box.right; ++px) {
                    const auto local = transform_point(to_paragraph, {px + 0.5, py + 0.5});
                    const auto alpha = mask.sample(local);
                    if (alpha == 0) {
                        continue;
                    }
                    if (first.content_left && px < *first.content_left) {
                        return {};
                    }
                    const auto offset = (static_cast<std::size_t>(py) * source.width + px) * 3;
                    const auto original = color_at(source, offset);
                    const auto cleared = std::lower_bound(erased.begin(), erased.end(), offset,
                        [](const auto &change, auto value) { return change.offset < value; });
                    const bool erased_pixel = cleared != erased.end() && cleared->offset == offset;
                    if (original != color_at(output, offset) ||
                        (!erased_pixel && color_distance(original, background) > 8)) {
                        return {};
                    }
                    const auto base = erased_pixel ? background : original;
                    auto color = base;
                    for (std::size_t i = 0; i < color.size(); ++i) {
                        color[i] = static_cast<int>(std::lround(color[i] + alpha * (ink[i] - color[i])));
                    }
                    painted |= color != base;
                    changes.push_back({offset, color});
                }
            }
            if (!painted) {
                return {};
            }
        }
        return changes;
    };

    // Try the original width first, then small horizontal adjustments inside clear pixels.
    constexpr int steps = 16;
    const double ink_height = regions.front().bottom - regions.front().top;
    const double minimum_ratio = std::clamp(12.0 / ink_height, 0.6, 0.7);
    for (int step = 0; step <= steps; ++step) {
        const double scale = original_scale * (1 - (1 - minimum_ratio) * step / steps);
        if (auto layout = try_layout(scale, 0, false)) {
            return layout;
        }
    }
    const double extra_width = std::min(12.0, ink_height * 0.45);
    for (int step = 0; step <= steps; ++step) {
        const double scale = original_scale * (1 - (1 - minimum_ratio) * step / steps);
        if (auto layout = try_layout(scale, extra_width, true)) {
            return layout;
        }
        if (auto layout = try_layout(scale, extra_width, false)) {
            return layout;
        }
    }
    return {};
}

} // namespace

void ImageTextEditor::replace_on_baselines(const RgbImage &source, RgbImage &output, const OcrResult &recognition,
                                           const std::vector<TextBaseline> &baselines, std::string_view replacement,
                                           const ImageTextStyle &style, std::optional<int> content_left) const {
    validate_source(source);
    if (output.width != source.width || output.height != source.height || output.pixels.size() != source.pixels.size() ||
        recognition.page.image_width != source.width || recognition.page.image_height != source.height) {
        throw std::invalid_argument("image dimensions do not match the baseline result");
    }
    if (baselines.empty()) {
        throw std::invalid_argument("no usable baselines for translated block");
    }
    std::string single_paragraph(replacement);
    std::replace_if(single_paragraph.begin(), single_paragraph.end(),
                    [](char c) { return c == '\r' || c == '\n' || c == '\t'; }, ' ');
    const auto wide = to_utf16(single_paragraph);
    const auto first = wide.find_first_not_of(L" ");
    if (first == std::wstring::npos) {
        throw std::invalid_argument("translation has no visible text");
    }
    const auto text = std::wstring_view(wide).substr(first, wide.find_last_not_of(L" ") - first + 1);

    const gdi_plus::Session session;
    const Gdiplus::FontFamily font(style.font_family.c_str());
    gdi_plus::check(font.GetLastStatus(), "cannot open image text font");
    const INT font_style = style.bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
    Gdiplus::GraphicsPath reference;
    const double font_baseline = make_glyphs(reference, "H", font, font_style).GetBottom();
    const Gdiplus::Font measure_font(&font, 100.0f, font_style, Gdiplus::UnitPixel);
    gdi_plus::check(measure_font.GetLastStatus(), "cannot prepare text measurement font");
    Gdiplus::Bitmap scratch(1, 1, PixelFormat32bppARGB);
    Gdiplus::Graphics graphics(&scratch);

    std::vector<BaselineArea> areas;
    std::vector<InkRegion> regions;
    std::vector<double> scales;
    for (const auto &baseline : baselines) {
        auto area = make_baseline_area(source, recognition, baseline, content_left);
        auto region = read_ink(source, area.crop, true, area.ink_seeds);
        Gdiplus::GraphicsPath original_path;
        const auto glyph = make_glyphs(original_path, area.original, font, font_style);
        scales.push_back((region.bottom - region.top) / glyph.Height);
        areas.push_back(std::move(area));
        regions.push_back(std::move(region));
    }
    const auto median = scales.begin() + scales.size() / 2;
    std::nth_element(scales.begin(), median, scales.end());
    const double original_scale = *median;
    bool allow_vertical_shift = false;
    const auto layout_at = [&](double scale) {
        return lay_out_paragraph(text, areas, regions, scale, graphics, measure_font, font, font_style,
                                 font_baseline, allow_vertical_shift);
    };
    double scale = original_scale;
    auto layout = layout_at(scale);
    if (!layout) {
        double upper = original_scale;
        scale = 0.7 * original_scale;
        layout = layout_at(scale);
        if (!layout) {
            if (const auto compact = compact_paragraph(source, output, text, areas, regions, original_scale,
                                                        font_baseline, graphics, measure_font, font, font_style)) {
                apply_changes(output, *compact);
                return;
            }
            // Keep shrinking within the original line areas and move glyphs inside the available vertical band.
            allow_vertical_shift = true;
            scale = original_scale;
            layout = layout_at(scale);
            while (!layout && scale > std::numeric_limits<Gdiplus::REAL>::epsilon()) {
                upper = scale;
                scale *= 0.5;
                layout = layout_at(scale);
            }
            if (!layout) {
                throw std::invalid_argument("translation does not fit inside the original text area");
            }
        }
        for (int attempt = 0; attempt < 9; ++attempt) {
            const double middle = (scale + upper) / 2;
            if (auto candidate = layout_at(middle)) {
                scale = middle;
                layout = std::move(candidate);
            } else {
                upper = middle;
            }
        }
    }

    std::vector<Change> changes;
    for (std::size_t row = 0; row < regions.size(); ++row) {
        if (row >= layout->size()) {
            collect_changes(source, output, regions[row], nullptr, true, changes);
            continue;
        }
        const auto &line = (*layout)[row];
        Gdiplus::GraphicsPath path;
        const auto glyph = make_glyphs(path, line.text, font, font_style);
        const auto mask = render_glyphs(path, glyph, line.x, line.y, scale);
        if (!collect_changes(source, output, regions[row], &mask, true, changes)) {
            throw std::invalid_argument("translated text produces no visible pixels");
        }
    }
    std::sort(changes.begin(), changes.end(), [](const auto &a, const auto &b) { return a.offset < b.offset; });
    if (std::adjacent_find(changes.begin(), changes.end(), [](const auto &a, const auto &b) {
        return a.offset == b.offset && a.color != b.color;
    }) != changes.end()) {
        throw std::invalid_argument("translated lines overlap inside the block");
    }
    apply_changes(output, changes);
}

RgbImage ImageTextEditor::replace(const RgbImage &source, const OcrTextFragment &fragment,
                                  std::string_view replacement, const ImageTextStyle &style) const {
    validate_source(source);
    auto output = source;
    apply_replacement(source, output, fragment, replacement, style);
    return output;
}

RgbImage ImageTextEditor::replace_many(const RgbImage &source, const OcrResult &recognition,
                                       const std::vector<ImageTextReplacement> &replacements,
                                       const ImageTextStyle &style) const {
    validate_source(source);
    if (source.width != recognition.page.image_width || source.height != recognition.page.image_height) {
        throw std::invalid_argument("image dimensions do not match the OCR result");
    }
    std::vector<const OcrTextFragment *> fragments;
    for (const auto &line : recognition.text_lines) {
        for (const auto &fragment : line.fragments) {
            fragments.push_back(&fragment);
        }
    }
    std::vector<bool> requested(fragments.size());
    for (const auto &replacement : replacements) {
        const auto id = replacement.fragment_id;
        if (id == 0 || id > fragments.size()) {
            throw std::out_of_range("fragment-id " + std::to_string(id) + " is outside the OCR results (" +
                                    std::to_string(fragments.size()) + " fragments)");
        }
        if (requested[id - 1]) {
            throw std::invalid_argument("duplicate fragment-id " + std::to_string(id));
        }
        requested[id - 1] = true;
    }

    auto output = source;
    for (const auto &replacement : replacements) {
        try {
            apply_replacement(source, output, *fragments[replacement.fragment_id - 1], replacement.text, style);
        } catch (const std::exception &error) {
            throw std::runtime_error("fragment " + std::to_string(replacement.fragment_id) + ": " + error.what());
        }
    }
    return output;
}
