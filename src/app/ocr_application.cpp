#include "ocr_application.h"

#include <stdexcept>
#include <utility>

OcrApplication::OcrApplication(OcrEngine &engine) noexcept : engine_(engine) {}

OcrResult OcrApplication::recognize_image(const std::filesystem::path &image_path) {
    return engine_.recognize(image_path);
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
