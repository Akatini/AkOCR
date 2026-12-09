#pragma once

#include <filesystem>
#include <memory>

#include "result.h"
#include "timings.h"

struct OcrModelPaths {
    std::filesystem::path detector;
    std::filesystem::path recognizer;
    std::filesystem::path dictionary;
};

class OcrEngine {
public:
    explicit OcrEngine(const OcrModelPaths &paths);
    ~OcrEngine();

    // 每次调用返回独立的一页结果。一个引擎可串行识别多张图片。
    OcrResult recognize(const std::filesystem::path &image_path);
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings &timings);

private:
    OcrResult recognize_impl(const std::filesystem::path &image_path, OcrTimings *timings);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};
