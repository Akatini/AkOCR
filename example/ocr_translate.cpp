#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "app/ocr_application.h"
#include "port_argument.h"
#include "translation/context.h"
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
    if (target_language.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("target language must not be blank");
    }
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
    const auto recognition = app.recognize_image(image_path);

    std::vector<std::string> lines;
    lines.reserve(recognition.text_lines.size());
    for (const auto &line : recognition.text_lines) {
        if (line.text.find_first_not_of(" \t\r\n") != std::string::npos) {
            lines.push_back(line.text);
        }
    }
    if (lines.empty()) {
        std::cerr << "No text recognized.\n";
        return 0;
    }

    // The example treats all recognized lines in the image as one paragraph.
    const auto line_count = lines.size();
    const TranslationContext context(std::move(lines), 1024);
    for (std::size_t index = 0; index < line_count; ++index) {
        const auto request = context.make_request(index, target_language);
        const auto translated = translator.translate(request);
        std::cout << request.text << '\n' << translated << "\n\n";
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << "OCR translation error: " << error.what() << '\n';
    return 1;
}
