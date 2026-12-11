#include <windows.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "config/yaml_config_store.h"
#include "ocr/engine.h"

int main(int argc, char **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 2) {
        throw std::invalid_argument("usage: multimodal_ocr_example [instance]");
    }
    const std::string instance = argc == 2 ? argv[1] : "deepseek";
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
    auto engine = OcrEngine::multimodal(config.multimodal.at(instance), provider);
    OcrTimings timings;
    const auto result = engine.recognize(root / "assets" / "images" / "test1.png", timings);
    const double elapsed = std::chrono::duration<double, std::milli>(timings.remote_request.elapsed).count();
    std::printf("%s (%s), request %s, %.0f ms\n", engine.active_device().name.c_str(),
                provider.model.c_str(), result.request_id.c_str(), elapsed);
    std::printf("Image: %d x %d, %zu detected regions\n\n%s\n", result.page.image_width,
                result.page.image_height, result.page.regions.size(), result.text.c_str());
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR error: %s\n", error.what());
    return 1;
}
