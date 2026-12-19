#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "image/image_text_editor.h"
#include "image/text_outline.h"
#include "ocr/engine.h"
#include "translation/engine.h"

struct ImageTranslationIssue {
    std::size_t line_index;
    std::string reason;
};

struct ImageTranslationResult {
    RgbImage image;
    std::string text;
    std::size_t edited_lines = 0;
    std::vector<ImageTranslationIssue> skipped;
    bool already_in_target_language = false;
    TranslationRequestCounts translation_requests{};
    bool all_text_preserved = false;
};

class OcrApplication {
public:
    // 复用调用方创建的引擎。引擎须比应用对象存活更久。
    explicit OcrApplication(OcrEngine &engine) noexcept;

    OcrResult recognize_image(const std::filesystem::path &image_path);

    // 按识别框组织正文和背景，返回按阅读顺序以换行连接的 UTF-8 译文。
    std::string translate_image_text(const std::filesystem::path &image_path,
                                     std::string_view target_language,
                                     const TranslationEngine &translator,
                                     std::size_t max_context_bytes = 2048);

    // 翻译整块正文，再将译文排到原基线上。失败的块保留原图文字及对应译文。
    ImageTranslationResult translate_image(const std::filesystem::path &image_path,
                                           std::string_view target_language,
                                           const TranslationEngine &translator,
                                           const ImageTextStyle &style = {},
                                           std::size_t max_context_bytes = 2048);

    RgbImage outline_image_text(const RgbImage &source, const OcrResult &recognition,
                                const ImageTextOutlineStyle &style = {}) const;

    // 片段来自 source 的识别结果，并带有原图裁图变换。
    RgbImage replace_image_text(const RgbImage &source, const OcrTextFragment &fragment,
                                std::string_view replacement, const ImageTextStyle &style = {}) const;

    // 复用原图的整页识别结果，将多个指定片段一次合成到一张图。
    RgbImage replace_image_text(const RgbImage &source, const OcrResult &recognition,
                                const std::vector<ImageTextReplacement> &replacements,
                                const ImageTextStyle &style = {}) const;

    // 在每个 OCR 片段内精确匹配原文，替换所有不重叠的出现位置。
    RgbImage replace_all_image_text(const RgbImage &source, const OcrResult &recognition,
                                    std::string_view original, std::string_view replacement,
                                    const ImageTextStyle &style = {}) const;

private:
    OcrEngine &engine_;
    ImageTextEditor image_editor_;
};
