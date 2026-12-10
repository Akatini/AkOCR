#pragma once

#include <filesystem>

#include "result.h"
#include "timings.h"

class TextDetector;
class TextRecognizer;

class OcrPipeline {
public:
    OcrPipeline(TextDetector &detector, TextRecognizer &recognizer, std::size_t rec_workers);

    std::size_t rec_worker_count() const noexcept { return rec_workers_; }

    // 识别图片中的文字
    OcrPage recognize_image(const std::filesystem::path &image_path, OcrTimings *timings = nullptr);

private:
    TextDetector &detector_;
    TextRecognizer &recognizer_;
    std::size_t rec_workers_;
};
