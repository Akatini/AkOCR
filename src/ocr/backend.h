#pragma once

#include <filesystem>

#include "result.h"
#include "timings.h"

class OcrBackend {
public:
    virtual ~OcrBackend() = default;
    virtual OcrResult recognize(const std::filesystem::path &image_path, OcrTimings *timings) = 0;
};
