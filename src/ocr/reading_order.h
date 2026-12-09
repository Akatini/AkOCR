#pragma once

#include "result.h"

std::vector<OcrLine> reading_order(const OcrPage &page);
std::string join_text_lines(const OcrPage &page, const std::vector<OcrLine> &lines);
