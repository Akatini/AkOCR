#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>

#include "ocr/engine.h"

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 2) {
        std::fputs("usage: ak_ocr <image>\n", stderr);
        return 1;
    }

    wchar_t exe_path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        std::fprintf(stderr, "cannot determine project directory\n");
        return 1;
    }

    const auto project_dir = std::filesystem::path(exe_path).parent_path().parent_path();
    const auto assets_dir = project_dir / "assets";
    const auto models_dir = assets_dir / "models";

    auto engine = OcrEngine::local({
        models_dir / "PP-OCRv5_server_det_infer.onnx",
        models_dir / "PP-OCRv5_server_rec_infer.onnx",
        models_dir / "ppocrv5_dict.txt"
    }, {}, {OcrExecutionProvider::automatic});
    const auto result = engine.recognize(std::filesystem::path(argv[1]));
    if (!result.text.empty()) {
        std::printf("%s\n", result.text.c_str());
    }

    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR error: %s\n", error.what());
    return 1;
}
