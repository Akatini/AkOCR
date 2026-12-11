#include <cstdio>
#include <filesystem>
#include <memory>
#include <stdexcept>

#include "image/encoded_image.h"
#include "image/gdi_plus.h"
#include "image/image_text_editor.h"
#include "ocr/engine.h"
#include "stb/stb_image.h"

namespace {

void save_png(const RgbImage &image, const std::filesystem::path &path) {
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
    const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    gdi_plus::check(bitmap.Save(path.c_str(), &png, nullptr), "cannot save edited PNG");
}

} // namespace

int main() try {
    SetConsoleOutputCP(CP_UTF8);
    wchar_t executable[MAX_PATH];
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto root = std::filesystem::path(executable).parent_path().parent_path();
    const auto models = root / "assets" / "models";
    const auto input = root / "assets" / "images" / "test5.png";
    const auto encoded = load_encoded_image(input, 32 * 1024 * 1024);
    int width = 0;
    int height = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> rgb(
        stbi_load_from_memory(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()), &width, &height, nullptr, 3),
        stbi_image_free);
    if (!rgb) {
        throw std::runtime_error("cannot decode test5.png");
    }
    const RgbImage source{width, height, {rgb.get(), rgb.get() + static_cast<std::size_t>(width) * height * 3}};

    auto engine = OcrEngine::local({models / "PP-OCRv5_server_det_infer.onnx",
                                   models / "PP-OCRv5_server_rec_infer.onnx", models / "ppocrv5_dict.txt"});
    const auto page = engine.recognize(input);
    const OcrTextFragment *target = nullptr;
    for (const auto &line : page.text_lines) {
        for (const auto &fragment : line.fragments) {
            if (fragment.text == u8"文字识别") {
                target = &fragment;
            }
        }
    }
    if (!target || !target->geometry) {
        throw std::runtime_error("could not find the target word in test5.png");
    }

    const ImageTextEditor editor;
    const ImageTextStyle style{L"Microsoft YaHei", true};
    const auto output = root / "build" / "image-text-edit-example";
    std::filesystem::create_directories(output);
    save_png(editor.replace(source, *target, target->text, style), output / "repainted.png");
    save_png(editor.replace(source, *target, u8"版面分析", style), output / "replaced.png");
    std::printf("Target: %s, angle: %.2f deg\n", target->text.c_str(), target->geometry->angle_degrees().value());
    std::puts("Saved build/image-text-edit-example/repainted.png and replaced.png");
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "Image text edit error: %s\n", error.what());
    return 1;
}
