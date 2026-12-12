#include "image_text_editor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "gdi_plus.h"
#include "image_preprocessor.h"
#include "ocr/result.h"

namespace {

using Color = std::array<int, 3>;

struct Pixel {
    std::size_t offset;
    ImagePoint local;
};

std::vector<Pixel> region_pixels(const RgbImage &source, const OcrCropGeometry &crop) {
    const auto source_to_crop = invert_image_transform(crop.crop_to_source);
    const double margin = std::max(6.0, crop.height / 3.0);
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

double ink_opacity(Color pixel, Color background, Color ink) {
    int dot = 0;
    int norm = 0;
    for (std::size_t c = 0; c < ink.size(); ++c) {
        const int delta = ink[c] - background[c];
        dot += (pixel[c] - background[c]) * delta;
        norm += delta * delta;
    }
    const double alpha = std::clamp(static_cast<double>(dot) / norm, 0.0, 1.0);
    for (std::size_t c = 0; c < ink.size(); ++c) {
        if (std::abs(pixel[c] - (background[c] + alpha * (ink[c] - background[c]))) > 8.0) {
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

Gdiplus::RectF make_glyphs(Gdiplus::GraphicsPath &path, std::string_view text,
                           const Gdiplus::FontFamily &font, INT style) {
    const auto wide = to_utf16(text);
    Gdiplus::RectF bounds;
    const Gdiplus::StringFormat format(Gdiplus::StringFormatFlagsNoFitBlackBox | Gdiplus::StringFormatFlagsNoClip);
    gdi_plus::check(path.AddString(wide.data(), static_cast<int>(wide.size()), &font, style, 100.0f,
                   Gdiplus::PointF(0, 0), &format), "cannot outline image text");
    gdi_plus::check(path.GetBounds(&bounds), "cannot measure image text");
    if (bounds.Width <= 0 || bounds.Height <= 0) {
        throw std::invalid_argument("image text has no visible glyphs");
    }
    return bounds;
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
    constexpr int padding = 2;
    GlyphMask mask{left - padding, top + (glyph.Y - old_glyph.Y) * scale - padding,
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

void validate_source(const RgbImage &source) {
    if (source.width <= 0 || source.height <= 0 || source.pixels.size() % 3 != 0 ||
        source.pixels.size() / 3 % source.width != 0 ||
        source.pixels.size() / 3 / source.width != static_cast<std::size_t>(source.height)) {
        throw std::invalid_argument("invalid RGB source image");
    }
}

void apply_replacement(const RgbImage &source, RgbImage &output, const OcrTextFragment &fragment,
                       std::string_view replacement, const ImageTextStyle &style) {
    if (!fragment.geometry || !fragment.crop || fragment.crop->width <= 0 || fragment.crop->height <= 0) {
        throw std::invalid_argument("image text editor requires a positioned OCR fragment with a crop transform");
    }
    const auto &crop = *fragment.crop;
    const auto pixels = region_pixels(source, crop);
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
            std::max({std::abs(sample[0] - background.color[0]), std::abs(sample[1] - background.color[1]),
                      std::abs(sample[2] - background.color[2])}) >= 32) {
            ink.add(sample);
        }
    }
    if (ink.count == 0) {
        throw std::invalid_argument("cannot estimate the original text color");
    }

    double left = std::numeric_limits<double>::infinity();
    double top = left;
    double right = -left;
    double bottom = -left;
    for (const auto &pixel : pixels) {
        const auto alpha = ink_opacity(color_at(source, pixel.offset), background.color, ink.color);
        if (alpha >= 0.5) {
            left = std::min(left, pixel.local.x - 0.5);
            top = std::min(top, pixel.local.y - 0.5);
            right = std::max(right, pixel.local.x + 0.5);
            bottom = std::max(bottom, pixel.local.y + 0.5);
        }
    }
    if (!(right > left && bottom > top)) {
        throw std::invalid_argument("cannot find original glyph bounds");
    }
    const auto mask = render_text(fragment.text, replacement, style, left, top, right - left, bottom - top);
    for (const auto &pixel : pixels) {
        const auto original = color_at(source, pixel.offset);
        const double new_alpha = mask.sample(pixel.local);
        const bool erase = ink_opacity(original, background.color, ink.color) > 0.01;
        if (!erase && new_alpha == 0) {
            continue;
        }
        auto edited = erase ? background.color : original;
        for (std::size_t c = 0; c < ink.color.size(); ++c) {
            edited[c] = static_cast<int>(std::lround(edited[c] + new_alpha * (ink.color[c] - edited[c])));
        }
        if (edited == original) {
            continue;
        }
        const auto previous = color_at(output, pixel.offset);
        if (previous != original && previous != edited) {
            throw std::invalid_argument("replacement overlaps a previous edit");
        }
        for (std::size_t c = 0; c < ink.color.size(); ++c) {
            output.pixels[pixel.offset + c] = static_cast<unsigned char>(edited[c]);
        }
    }
}

} // namespace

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
