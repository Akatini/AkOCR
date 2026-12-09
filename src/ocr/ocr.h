#pragma once

#include <filesystem>

#include "result.h"

class TextDetector;
class TextRecognizer;

class OcrPipeline {
public:
    OcrPipeline(TextDetector &detector, TextRecognizer &recognizer);

    // 识别图片中的文字
    OcrPage recognize_image(const std::filesystem::path &image_path);

private:
    TextDetector &detector_;
    TextRecognizer &recognizer_;
};
