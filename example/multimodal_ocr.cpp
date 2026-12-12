#include <windows.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include "config/yaml_config_store.h"
#include "ocr/engine.h"
#include "utf8_argument.h"

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    const bool use_detector = argc > 2 && std::wstring_view(argv[argc - 1]) == L"--det";
    const int positional = argc - (use_detector ? 1 : 0);
    if (positional < 2 || positional > 3 || std::wstring_view(argv[1]).substr(0, 2) == L"--" ||
        (positional == 3 && std::wstring_view(argv[2]).substr(0, 2) == L"--")) {
        throw std::invalid_argument("usage: multimodal_ocr_example <image> [instance] [--det]");
    }
    const std::filesystem::path input(argv[1]);
    const std::string instance = positional == 3 ? utf8_argument(argv[2]) : "deepseek";
    wchar_t executable[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto root = std::filesystem::path(executable).parent_path().parent_path();
    const auto config_dir = root / "config";
    const auto config = load_ocr_config(config_dir);
    const auto providers = load_ocr_providers_config(config_dir);
    if (config.multimodal.count(instance) == 0 || providers.multimodal.count(instance) == 0) {
        throw std::runtime_error("missing user or provider configuration for multimodal." + instance);
    }
    const auto &provider = providers.multimodal.at(instance);
    auto engine = use_detector
        ? OcrEngine::multimodal_with_detector(config.multimodal.at(instance), provider,
              root / "assets" / "models" / "PP-OCRv5_server_det_infer.onnx")
        : OcrEngine::multimodal(config.multimodal.at(instance), provider);
    OcrTimings timings;
    const auto result = engine.recognize(input, timings);
    const double elapsed = std::chrono::duration<double, std::milli>(timings.remote_request.elapsed).count();
    std::printf("%s (%s), %zu remote requests, %.0f ms\n", engine.active_device().name.c_str(),
                provider.model.c_str(), timings.remote_request.calls, elapsed);
    std::printf("Image: %s (%d x %d), %zu text lines, %zu detected regions\n", input.u8string().c_str(), result.page.image_width,
                result.page.image_height, result.text_lines.size(), result.page.regions.size());
    for (const auto &line : result.text_lines) {
        for (const auto &fragment : line.fragments) {
            if (fragment.geometry) {
                const auto &box = fragment.geometry->bounds;
                const char *source = fragment.geometry->source == OcrGeometrySource::local_detector
                    ? "detector" : "model estimate";
                std::printf("  [%d, %d) x [%d, %d) (%s) %s\n", box.left, box.right, box.top,
                            box.bottom, source, fragment.text.c_str());
            } else {
                std::printf("  %s\n", fragment.text.c_str());
            }
        }
    }
    std::printf("\n%s\n", result.text.c_str());
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR error: %s\n", error.what());
    return 1;
}
