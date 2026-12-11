#include "contact_sheet.h"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <wrl/client.h>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace {

constexpr int gap = 8;
constexpr int inset = 7;
constexpr int label_height = 27;
constexpr int target_width = 740;
constexpr int max_sheet_edge = 8192;

struct Tile {
    const NumberedTextBox &region;
    int x;
    int y;
    int width;
    int height;
};

void check(Gdiplus::Status status) {
    if (status != Gdiplus::Ok) {
        throw std::runtime_error("cannot render OCR contact sheet (GDI+ " + std::to_string(status) + ")");
    }
}

class GdiPlus {
public:
    GdiPlus() {
        Gdiplus::GdiplusStartupInput options;
        check(Gdiplus::GdiplusStartup(&token_, &options, nullptr));
    }

    ~GdiPlus() { Gdiplus::GdiplusShutdown(token_); }
    GdiPlus(const GdiPlus &) = delete;
    GdiPlus &operator=(const GdiPlus &) = delete;

private:
    ULONG_PTR token_ = 0;
};

std::vector<unsigned char> encode_png(Gdiplus::Bitmap &bitmap) {
    const CLSID png_encoder{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    Microsoft::WRL::ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()))) {
        throw std::runtime_error("cannot allocate OCR contact sheet PNG stream");
    }
    check(bitmap.Save(stream.Get(), &png_encoder, nullptr));
    STATSTG info{};
    if (FAILED(stream->Stat(&info, STATFLAG_NONAME)) || info.cbSize.HighPart != 0 || info.cbSize.LowPart == 0 ||
        FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr))) {
        throw std::runtime_error("cannot read OCR contact sheet PNG stream");
    }
    std::vector<unsigned char> bytes(info.cbSize.LowPart);
    ULONG read = 0;
    if (stream->Read(bytes.data(), info.cbSize.LowPart, &read) != S_OK || read != info.cbSize.LowPart) {
        throw std::runtime_error("incomplete OCR contact sheet PNG");
    }
    return bytes;
}

}

std::vector<unsigned char> make_contact_sheet(const unsigned char *rgb, int image_width,
                                              const std::vector<NumberedTextBox> &boxes) {
    std::vector<Tile> tiles;
    tiles.reserve(boxes.size());
    int x = gap;
    int y = gap;
    int row_height = 0;
    int sheet_width = 0;
    for (const auto &region : boxes) {
        const auto &box = region.box;
        const int width = std::max(64, box.right - box.left) + 2 * inset;
        const int height = box.bottom - box.top + label_height + gap;
        if (x > gap && x + width + gap > target_width) {
            x = gap;
            y += row_height + gap;
            row_height = 0;
        }
        tiles.push_back({region, x, y, width, height});
        x += width + gap;
        sheet_width = std::max(sheet_width, x);
        row_height = std::max(row_height, height);
    }
    const int sheet_height = y + row_height + gap;
    if (sheet_width <= 0 || sheet_width > max_sheet_edge || sheet_height > max_sheet_edge) {
        throw std::runtime_error("OCR contact sheet is empty or exceeds the image dimension limit");
    }

    GdiPlus gdiplus;
    Gdiplus::Bitmap bitmap(sheet_width, sheet_height, PixelFormat24bppRGB);
    {
        Gdiplus::Graphics graphics(&bitmap);
        check(graphics.Clear(Gdiplus::Color(29, 35, 44)));
        Gdiplus::Pen border(Gdiplus::Color(144, 159, 181));
        Gdiplus::SolidBrush ink(Gdiplus::Color(225, 234, 247));
        Gdiplus::Font font(L"Consolas", 17.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        for (const auto &tile : tiles) {
            const auto label = L"ID " + std::to_wstring(tile.region.id);
            check(graphics.DrawRectangle(&border, tile.x, tile.y, tile.width - 1, tile.height - 1));
            check(graphics.DrawString(label.c_str(), -1, &font,
                Gdiplus::PointF(static_cast<float>(tile.x + 6), static_cast<float>(tile.y + 3)), &ink));
        }
    }

    const Gdiplus::Rect full(0, 0, sheet_width, sheet_height);
    Gdiplus::BitmapData pixels{};
    check(bitmap.LockBits(&full, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeWrite, PixelFormat24bppRGB, &pixels));
    for (const auto &tile : tiles) {
        const auto &box = tile.region.box;
        for (int row = 0; row < box.bottom - box.top; ++row) {
            const auto *source = rgb + (static_cast<std::size_t>(box.top + row) * image_width + box.left) * 3;
            auto *target = static_cast<unsigned char *>(pixels.Scan0) +
                static_cast<std::ptrdiff_t>(tile.y + label_height + row) * pixels.Stride + (tile.x + inset) * 3;
            for (int column = 0; column < box.right - box.left; ++column) {
                target[0] = source[2];
                target[1] = source[1];
                target[2] = source[0];
                target += 3;
                source += 3;
            }
        }
    }
    check(bitmap.UnlockBits(&pixels));
    return encode_png(bitmap);
}
