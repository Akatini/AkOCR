#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "text_baseline.h"

struct BaselineExtension {
    std::optional<TextQuad> available_area;
    std::vector<TextBaseline> added;
};

// Use the baselines of one paragraph, in reading order. The preview extends
// downwards inside the existing paragraph width on a uniform background.
BaselineExtension extend_text_baselines(const RgbImage &source, const OcrResult &recognition,
                                        const std::vector<TextBaseline> &paragraph, std::size_t extra_lines);
