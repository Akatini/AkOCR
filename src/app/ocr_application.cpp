#include "ocr_application.h"

#include "translation/context.h"

#include <stdexcept>
#include <utility>
#include <vector>

OcrApplication::OcrApplication(OcrEngine &engine) noexcept : engine_(engine) {}

OcrResult OcrApplication::recognize_image(const std::filesystem::path &image_path) {
    return engine_.recognize(image_path);
}

std::string OcrApplication::translate_image_text(const std::filesystem::path &image_path,
                                                 std::string_view target_language,
                                                 const TranslationEngine &translator) {
    if (target_language.find_first_not_of(" \t\r\n") == std::string_view::npos) {
        throw std::invalid_argument("target language must not be blank");
    }

    auto recognition = recognize_image(image_path);
    std::vector<std::string> lines;
    lines.reserve(recognition.text_lines.size());
    for (auto &line : recognition.text_lines) {
        if (line.text.find_first_not_of(" \t\r\n") != std::string::npos) {
            lines.push_back(std::move(line.text));
        }
    }

    constexpr std::size_t context_budget = 1024;
    const auto line_count = lines.size();
    const TranslationContext context(std::move(lines), context_budget);
    std::string translated_text;
    for (std::size_t index = 0; index < line_count; ++index) {
        if (index != 0) {
            translated_text += '\n';
        }
        translated_text += translator.translate(context.make_request(index, target_language));
    }
    return translated_text;
}

RgbImage OcrApplication::outline_image_text(const RgbImage &source, const OcrResult &recognition,
                                            const ImageTextOutlineStyle &style) const {
    return draw_text_outlines(source, recognition, style);
}

RgbImage OcrApplication::replace_image_text(const RgbImage &source, const OcrTextFragment &fragment,
                                            std::string_view replacement, const ImageTextStyle &style) const {
    return image_editor_.replace(source, fragment, replacement, style);
}

RgbImage OcrApplication::replace_image_text(const RgbImage &source, const OcrResult &recognition,
                                            const std::vector<ImageTextReplacement> &replacements,
                                            const ImageTextStyle &style) const {
    return image_editor_.replace_many(source, recognition, replacements, style);
}

RgbImage OcrApplication::replace_all_image_text(const RgbImage &source, const OcrResult &recognition,
                                                std::string_view original, std::string_view replacement,
                                                const ImageTextStyle &style) const {
    if (original.empty() || replacement.empty()) {
        throw std::invalid_argument("replace-all requires nonempty original and replacement text");
    }

    std::vector<ImageTextReplacement> edits;
    std::size_t id = 0;
    for (const auto &line : recognition.text_lines) {
        for (const auto &fragment : line.fragments) {
            ++id;
            const auto first = fragment.text.find(original);
            if (first == std::string::npos || original == replacement) {
                continue;
            }
            auto text = fragment.text;
            for (auto pos = first; pos != std::string::npos; pos = text.find(original, pos + replacement.size())) {
                text.replace(pos, original.size(), replacement);
            }
            edits.push_back({id, std::move(text)});
        }
    }
    return replace_image_text(source, recognition, edits, style);
}
