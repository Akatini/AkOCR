#include <filesystem>
#include <iostream>
#include <stdexcept>

#include "app/ocr_application.h"
#include "port_argument.h"
#include "translation/engine.h"
#include "utf8_argument.h"

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 4) {
        std::cerr << "Usage: ocr_translate_example IMAGE TARGET_LANGUAGE PORT\n";
        return 2;
    }

    const std::filesystem::path image_path(argv[1]);
    const auto target_language = utf8_argument(argv[2]);
    const auto translator = TranslationEngine::local(parse_port(utf8_argument(argv[3])));

    wchar_t executable[MAX_PATH];
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto models = std::filesystem::path(executable).parent_path().parent_path() / "assets" / "models";
    auto engine = OcrEngine::local({
        models / "PP-OCRv5_server_det_infer.onnx",
        models / "PP-OCRv5_server_rec_infer.onnx",
        models / "ppocrv5_dict.txt"
    }, {}, {OcrExecutionProvider::automatic});
    OcrApplication app(engine);
    const auto translated = app.translate_image_text(image_path, target_language, translator);
    if (translated.empty()) {
        std::cerr << "No text recognized.\n";
    } else {
        std::cout << translated << '\n';
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << "OCR translation error: " << error.what() << '\n';
    return 1;
}
