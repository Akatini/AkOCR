#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "app/ocr_application.h"
#include "image/encoded_image.h"
#include "image_png.h"
#include "image/text_baseline.h"
#include "stb/stb_image.h"
#include "utf8_argument.h"

namespace {

std::size_t positive_count(std::wstring_view arg) {
    if (arg.empty() || arg.find_first_not_of(L"0123456789") != std::wstring_view::npos) {
        throw std::invalid_argument("expected a positive integer");
    }
    const auto count = std::stoull(std::wstring(arg));
    if (count == 0 || count > (std::numeric_limits<std::size_t>::max)()) {
        throw std::invalid_argument("expected a positive integer in range");
    }
    return static_cast<std::size_t>(count);
}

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

} // namespace

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    const auto show_usage = [] {
        throw std::invalid_argument(
            "usage: image_text_edit_example <image> [--outline [--color #RRGGBB] [--thickness pixels]]\n"
            "       image_text_edit_example <image> --baselines\n"
            "       image_text_edit_example <image> --baseline-preview FIRST LAST EXTRA_LINES\n"
            "       image_text_edit_example <image> <id> <text> [--replace <id> <text>]... [font-family] [--bold]\n"
            "       image_text_edit_example <image> --replace-all <original> <text> [font-family] [--bold]");
    };
    if (argc < 2) {
        show_usage();
    }
    const std::filesystem::path input(argv[1]);
    const bool outline = argc == 2 || std::wstring_view(argv[2]) == L"--outline";
    const bool baselines = argc > 2 && std::wstring_view(argv[2]) == L"--baselines";
    const bool baseline_preview = argc > 2 && std::wstring_view(argv[2]) == L"--baseline-preview";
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
    } else if (baseline_preview) {
        if (argc != 6) {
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
    if (baseline_preview) {
        const auto first = positive_count(argv[3]);
        const auto last = positive_count(argv[4]);
        const auto count = positive_count(argv[5]);
        const auto guides = estimate_text_baselines(source, page);
        if (first >= last || last > guides.size()) {
            throw std::invalid_argument("select at least two existing baselines in reading order");
        }
        const std::vector<TextBaseline> paragraph(guides.begin() + (first - 1), guides.begin() + last);
        const auto extension = extend_text_baselines(source, page, paragraph, count);
        const auto path = output / (input.stem().wstring() + L"-baseline-preview.png");
        save_png(source, path, paragraph, &extension);
        std::printf("Added %zu of %zu requested baselines\nSaved %s\n",
                    extension.added.size(), count, path.u8string().c_str());
        return 0;
    }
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
