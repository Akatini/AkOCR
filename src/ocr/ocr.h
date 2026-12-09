#pragma once

#include <string>
#include <vector>

#include "det/det.h"

class TextRecognizer;

// 所有坐标以原图为准，right 和 bottom 不包含在框内。
struct OcrRect {
    int left;
    int top;
    int right;
    int bottom;
};

struct OcrRecognition {
    TextBox detection;
    OcrRect crop;
    std::string text;
    float rec_score;
    bool accepted;
    bool from_local_detection;
};

struct OcrRegion {
    TextBox detection;
    std::vector<TextBox> local_detections;
    std::vector<OcrRecognition> recognitions;
};

struct OcrPage {
    int image_width = 0;
    int image_height = 0;
    // regions 的下标对应首次检测的框编号。
    std::vector<OcrRegion> regions;
};

class OcrPipeline {
public:
    OcrPipeline(TextDetector &detector, TextRecognizer &recognizer);

    // 识别图片中的文字
    OcrPage recognize_image(const char *image_path);

private:
    TextDetector &detector_;
    TextRecognizer &recognizer_;
};
