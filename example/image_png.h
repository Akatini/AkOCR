#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include "image/gdi_plus.h"
#include "image/text_baseline.h"

inline void save_png(const RgbImage &image, const std::filesystem::path &path,
              const std::vector<TextBaseline> &baselines = {}) {
    const gdi_plus::Session session;
    Gdiplus::Bitmap bitmap(image.width, image.height, PixelFormat24bppRGB);
    const Gdiplus::Rect rect(0, 0, image.width, image.height);
    Gdiplus::BitmapData bits{};
    gdi_plus::check(bitmap.LockBits(&rect, Gdiplus::ImageLockModeWrite, PixelFormat24bppRGB, &bits),
                    "cannot prepare PNG pixels");
    for (int y = 0; y < image.height; ++y) {
        auto *row = static_cast<unsigned char *>(bits.Scan0) + static_cast<std::ptrdiff_t>(y) * bits.Stride;
        const auto *rgb = image.pixels.data() + static_cast<std::size_t>(y) * image.width * 3;
        for (int x = 0; x < image.width; ++x) {
            row[3 * x] = rgb[3 * x + 2];
            row[3 * x + 1] = rgb[3 * x + 1];
            row[3 * x + 2] = rgb[3 * x];
        }
    }
    gdi_plus::check(bitmap.UnlockBits(&bits), "cannot release PNG pixels");
    if (!baselines.empty()) {
        Gdiplus::Graphics graphics(&bitmap);
        gdi_plus::check(graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias), "cannot smooth baselines");
        Gdiplus::Pen halo(Gdiplus::Color(255, 255, 255), 3.5f);
        Gdiplus::Pen detected(Gdiplus::Color(216, 0, 101), 2.0f);
        Gdiplus::Pen fallback(Gdiplus::Color(187, 96, 0), 2.0f);
        gdi_plus::check(fallback.SetDashStyle(Gdiplus::DashStyleDash), "cannot set baseline dash style");
        for (const auto &baseline : baselines) {
            const Gdiplus::PointF from(static_cast<float>(baseline.start.x), static_cast<float>(baseline.start.y));
            const Gdiplus::PointF to(static_cast<float>(baseline.end.x), static_cast<float>(baseline.end.y));
            gdi_plus::check(graphics.DrawLine(&halo, from, to), "cannot draw baseline halo");
            gdi_plus::check(graphics.DrawLine(baseline.estimated_from_pixels ? &detected : &fallback, from, to),
                            "cannot draw baseline");
        }
    }
    const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    gdi_plus::check(bitmap.Save(path.c_str(), &png, nullptr), "cannot save edited PNG");
}
