#pragma once

#include "result.h"

std::vector<OcrLine> reading_order(const OcrPage &page);
std::vector<OcrTextLine> make_text_lines(const OcrPage &page, const std::vector<OcrLine> &lines);
std::string join_text_lines(const std::vector<OcrTextLine> &lines);
