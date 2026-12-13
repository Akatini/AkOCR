#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "image/text_baseline.h"

class TranslationEngine;

struct TranslatedOcrBlock {
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    std::string original;
    std::string translated;
};

// Text output and image output use the same blocks and context.
std::vector<TranslatedOcrBlock> translate_ocr_blocks(const OcrResult &recognition,
                                                     const std::vector<TextBaseline> &baselines,
                                                     std::string_view target_language,
                                                     const TranslationEngine &translator, std::size_t max_context_bytes);
