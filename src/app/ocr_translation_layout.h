#pragma once

#include <string>
#include <vector>

struct OcrTextLine;

// Each region contains translation blocks in reading order. Context stays within that region.
std::vector<std::vector<std::string>> make_ocr_translation_regions(const std::vector<OcrTextLine> &lines);
