#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ocr.h"

struct OcrTextRef {
    std::size_t region_index;
    std::size_t recognition_index;
};

using OcrLine = std::vector<OcrTextRef>;

std::vector<OcrLine> reading_order(const OcrPage &page);
std::string join_text_lines(const OcrPage &page, const std::vector<OcrLine> &lines);
