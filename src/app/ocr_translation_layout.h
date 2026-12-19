#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "image/text_baseline.h"

class TranslationEngine;
struct TranslationRequestCounts;

struct TranslatedOcrBlock {
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    std::string original;
    std::string translated;
    std::size_t blank_lines_before = 0;
    std::optional<int> content_left;
    bool preserved = false;
};

// Text output and image output use the same blocks and context.
std::vector<TranslatedOcrBlock> translate_ocr_blocks(const OcrResult &recognition,
                                                     const RgbImage &source,
                                                     const std::vector<TextBaseline> &baselines,
                                                     std::string_view target_language,
                                                     const TranslationEngine &translator, std::size_t max_context_bytes,
                                                     TranslationRequestCounts *counts = nullptr);
std::string format_translated_ocr_text(const std::vector<TranslatedOcrBlock> &blocks);
