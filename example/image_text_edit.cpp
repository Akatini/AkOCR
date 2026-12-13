#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "app/ocr_application.h"
#include "image/encoded_image.h"
#include "image/gdi_plus.h"
#include "image/text_baseline.h"
#include "stb/stb_image.h"
#include "utf8_argument.h"

namespace {

ImageTextReplacement read_replacement(const wchar_t *id, const wchar_t *text) {
    const std::wstring_view id_arg(id);
    if (id_arg.empty() || id_arg.find_first_not_of(L"0123456789") != std::wstring_view::npos) {
        throw std::invalid_argument("fragment-id must be a positive integer");
    }
    const auto number = std::stoull(std::wstring(id_arg));
    if (number == 0 || number > std::numeric_limits<std::size_t>::max()) {
        throw std::invalid_argument("fragment-id must be a positive integer in range");
    }
    return {static_cast<std::size_t>(number), utf8_argument(text)};
}

ImageTextOutlineStyle read_outline_style(int argc, wchar_t **argv) {
    ImageTextOutlineStyle style;
    for (int i = 3; i < argc; i += 2) {
        const std::wstring_view option(argv[i]);
        if (i + 1 >= argc) {
            throw std::invalid_argument("outline options require a value");
        }
        const std::wstring_view value(argv[i + 1]);
        if (option == L"--color") {
            if (value.size() != 7 || value.front() != L'#' ||
                value.find_first_not_of(L"0123456789abcdefABCDEF", 1) != std::wstring_view::npos) {
                throw std::invalid_argument("outline color must be #RRGGBB");
            }
            const auto rgb = std::stoul(std::wstring(value.substr(1)), nullptr, 16);
            style.color = std::array<unsigned char, 3>{
                static_cast<unsigned char>(rgb >> 16),
                static_cast<unsigned char>((rgb >> 8) & 0xff),
                static_cast<unsigned char>(rgb & 0xff)
            };
        } else if (option == L"--thickness") {
            if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring_view::npos) {
                throw std::invalid_argument("outline thickness must be a positive integer");
            }
            style.thickness = std::stoi(std::wstring(value));
            if (style.thickness == 0) {
                throw std::invalid_argument("outline thickness must be a positive integer");
            }
        } else {
            throw std::invalid_argument("outline options are --color and --thickness");
        }
    }
    return style;
}

void save_png(const RgbImage &image, const std::filesystem::path &path,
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

} // namespace

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    const auto show_usage = [] {
        throw std::invalid_argument(
            "usage: image_text_edit_example <image> [--outline [--color #RRGGBB] [--thickness pixels]]\n"
            "       image_text_edit_example <image> --baselines\n"
            "       image_text_edit_example <image> <id> <text> [--replace <id> <text>]... [font-family] [--bold]\n"
            "       image_text_edit_example <image> --replace-all <original> <text> [font-family] [--bold]");
    };
    if (argc < 2) {
        show_usage();
    }
    const std::filesystem::path input(argv[1]);
    const bool outline = argc == 2 || std::wstring_view(argv[2]) == L"--outline";
    const bool baselines = argc > 2 && std::wstring_view(argv[2]) == L"--baselines";
    const bool replace_all = argc > 2 && std::wstring_view(argv[2]) == L"--replace-all";
    std::vector<ImageTextReplacement> replacements;
    std::string original;
    std::string replacement;
    ImageTextStyle style;
    ImageTextOutlineStyle outline_style;
    if (outline) {
        outline_style = read_outline_style(argc, argv);
    } else if (baselines) {
        if (argc != 3) {
            show_usage();
        }
    } else {
        if (argc < 4) {
            show_usage();
        }
        int next;
        if (replace_all) {
            if (argc < 5) {
                show_usage();
            }
            original = utf8_argument(argv[3]);
            replacement = utf8_argument(argv[4]);
            next = 5;
        } else {
            replacements.push_back(read_replacement(argv[2], argv[3]));
            next = 4;
            while (next < argc && std::wstring_view(argv[next]) == L"--replace") {
                if (argc - next < 3) {
                    show_usage();
                }
                replacements.push_back(read_replacement(argv[next + 1], argv[next + 2]));
                next += 3;
            }
        }
        if (next < argc && std::wstring_view(argv[next]).substr(0, 2) != L"--") {
            style.font_family = argv[next++];
        }
        if (next < argc && std::wstring_view(argv[next]) == L"--bold") {
            style.bold = true;
            ++next;
        }
        if (next != argc) {
            show_usage();
        }
    }
    wchar_t executable[MAX_PATH];
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto root = std::filesystem::path(executable).parent_path().parent_path();
    const auto models = root / "assets" / "models";
    auto engine = OcrEngine::local({models / "PP-OCRv5_server_det_infer.onnx",
                                   models / "PP-OCRv5_server_rec_infer.onnx", models / "ppocrv5_dict.txt"});
    OcrApplication app(engine);
    const auto page = app.recognize_image(input);
    if (outline) {
        std::size_t id = 0;
        for (const auto &line : page.text_lines) {
            for (const auto &fragment : line.fragments) {
                std::printf("%zu. %s", ++id, fragment.text.c_str());
                if (fragment.geometry) {
                    const auto &box = fragment.geometry->bounds;
                    std::printf(" [%d, %d) x [%d, %d)", box.left, box.right, box.top, box.bottom);
                }
                std::puts(fragment.geometry && fragment.crop ? "" : " (no edit geometry)");
            }
        }
        if (id == 0) {
            std::puts("No text fragments found.");
        }
    }
    const auto encoded = load_encoded_image(input, 32 * 1024 * 1024);
    int width = 0;
    int height = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> rgb(
        stbi_load_from_memory(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()), &width, &height, nullptr, 3),
        stbi_image_free);
    if (!rgb) {
        throw std::runtime_error("cannot decode image: " + input.u8string());
    }
    const RgbImage source{width, height, {rgb.get(), rgb.get() + static_cast<std::size_t>(width) * height * 3}};
    const auto output = root / "output" / "image-text-edit-example";
    std::filesystem::create_directories(output);
    if (baselines) {
        const auto guides = estimate_text_baselines(source, page);
        const auto path = output / (input.stem().wstring() + L"-baselines.png");
        save_png(source, path, guides);
        for (const auto &guide : guides) {
            std::printf("Line %zu  (%.1f, %.1f) -> (%.1f, %.1f)  %s\n",
                        guide.line_index + 1, guide.start.x, guide.start.y, guide.end.x, guide.end.y,
                        guide.estimated_from_pixels ? "ink" : "box");
        }
        std::printf("Saved %zu baselines to %s\n", guides.size(), path.u8string().c_str());
        return 0;
    }
    if (outline) {
        const auto path = output / (input.stem().wstring() + L"-outlined.png");
        save_png(app.outline_image_text(source, page, outline_style), path);
        std::printf("Saved %s\n", path.u8string().c_str());
        return 0;
    }
    const auto edited = replace_all
        ? app.replace_all_image_text(source, page, original, replacement, style)
        : app.replace_image_text(source, page, replacements, style);
    std::wstring suffix = L"-edited";
    if (replace_all) {
        suffix = L"-replaced-all";
    } else if (replacements.size() == 1) {
        suffix = L"-fragment-" + std::to_wstring(replacements.front().fragment_id);
    }
    const auto output_path = output / (input.stem().wstring() + suffix + L".png");
    save_png(edited, output_path);
    if (!replace_all) {
        std::printf("Replaced %zu text fragment(s)\n", replacements.size());
    }
    std::printf("Saved %s\n", output_path.u8string().c_str());
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "Image text edit error: %s\n", error.what());
    return 1;
}
