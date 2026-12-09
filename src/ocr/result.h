#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "image/text_box.h"

// 所有框都使用原图坐标，right 和 bottom 不包含在框内。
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

struct OcrTextRef {
    std::size_t region_index;
    std::size_t recognition_index;
};

using OcrLine = std::vector<OcrTextRef>;

struct OcrResult {
    OcrPage page;
    // 每个引用分别指向 page.regions 和该区域的 recognitions。
    std::vector<OcrLine> lines;
    std::string text;
};
