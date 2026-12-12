#include "ocr_application.h"

OcrApplication::OcrApplication(OcrEngine &engine) noexcept : engine_(engine) {}

OcrResult OcrApplication::recognize_image(const std::filesystem::path &image_path) {
    return engine_.recognize(image_path);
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
