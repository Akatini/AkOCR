#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "config/yaml_config_store.h"
#include "ocr/engine.h"
#include "utf8_argument.h"

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 2 || argc > 3) {
        throw std::invalid_argument("usage: tencent_ocr_example <image> [instance]");
    }
    const std::filesystem::path input(argv[1]);
    const std::string instance = argc == 3 ? utf8_argument(argv[2]) : "tencent";
    wchar_t executable[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto root = std::filesystem::path(executable).parent_path().parent_path();
    const auto config_dir = root / "config";
    const auto config = load_ocr_config(config_dir);
    const auto providers = load_ocr_providers_config(config_dir);
    if (config.ocr_services.count(instance) == 0 || providers.ocr_services.count(instance) == 0) {
        throw std::runtime_error("missing user or provider configuration for ocr_services." + instance);
    }
    auto engine = OcrEngine::tencent_cloud(config.ocr_services.at(instance), providers.ocr_services.at(instance));
    OcrTimings timings;
    const auto result = engine.recognize(input, timings);
    const double elapsed = std::chrono::duration<double, std::milli>(timings.remote_request.elapsed).count();

    std::printf("%s, request %s, %.0f ms\n", engine.active_device().name.c_str(),
                result.request_id.c_str(), elapsed);
    std::printf("Image: %d x %d, %zu text lines, %zu detected regions\n",
                result.page.image_width, result.page.image_height, result.text_lines.size(), result.page.regions.size());
    for (const auto &line : result.text_lines) {
        for (const auto &fragment : line.fragments) {
            std::printf("  %s", fragment.text.c_str());
            if (fragment.recognition_score) {
                std::printf(", rec=%.2f", *fragment.recognition_score);
            }
            if (!fragment.geometry) {
                std::printf("\n");
                continue;
            }
            const auto &box = fragment.geometry->bounds;
            std::printf(", [%d, %d) x [%d, %d)\n", box.left, box.right, box.top, box.bottom);
            if (fragment.geometry->polygon) {
                std::printf("    Polygon");
                for (const auto &point : *fragment.geometry->polygon) {
                    std::printf(" (%g, %g)", point.x, point.y);
                }
                std::printf("\n");
            }
        }
    }
    std::printf("\n%s\n", result.text.c_str());
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR error: %s\n", error.what());
    return 1;
}
