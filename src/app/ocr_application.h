#pragma once

#include <filesystem>
#include <string_view>

#include "image/image_text_editor.h"
#include "ocr/engine.h"

class OcrApplication {
public:
    // 复用调用方创建的引擎。引擎须比应用对象存活更久。
    explicit OcrApplication(OcrEngine &engine) noexcept;

    OcrResult recognize_image(const std::filesystem::path &image_path);

    // 片段来自 source 的识别结果，并带有原图裁图变换。
    RgbImage replace_image_text(const RgbImage &source, const OcrTextFragment &fragment,
                                std::string_view replacement, const ImageTextStyle &style = {}) const;

private:
    OcrEngine &engine_;
    ImageTextEditor image_editor_;
};
