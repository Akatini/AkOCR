#pragma once

#include <cstddef>
#include <optional>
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

enum class OcrGeometrySource {
    local_detector,
    ocr_service,
    multimodal_estimate
};

struct OcrGeometry {
    OcrRect bounds;
    std::optional<TextQuad> polygon;
    OcrGeometrySource source;

    // 从左右边中点的连线计算，逆时针为正。只有矩形时返回空值。
    std::optional<double> angle_degrees() const noexcept;
};

struct OcrCropGeometry {
    OcrRect bounds;
    TextQuad polygon;
    // 识别预处理前的裁图尺寸，以及裁图像素到原图的变换。
    int width;
    int height;
    ImageTransform crop_to_source;

    static OcrCropGeometry from_rectangle(OcrRect bounds) noexcept;
};

struct OcrTextFragment {
    std::string text;
    std::optional<OcrGeometry> geometry;
    std::optional<float> detection_score;
    std::optional<float> recognition_score;
    // 实际送去识别的范围，含裁剪时的留边，使用原图坐标。
    std::optional<OcrCropGeometry> crop{};
};

struct OcrTextLine {
    std::string text;
    std::vector<OcrTextFragment> fragments;
};

struct OcrRecognition {
    TextBox detection; // score 为 -1 时，后端未提供独立检测分数。
    std::optional<OcrCropGeometry> crop;
    std::string text;
    float rec_score; // 模型或服务提供的 0～1 识别分数。
    bool accepted;
    bool from_local_detection;
    OcrGeometrySource geometry_source = OcrGeometrySource::local_detector;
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
    std::string request_id; // 首个远程服务请求编号
    std::vector<OcrTextLine> text_lines; // 各后端共用的阅读顺序和原图定位
    std::vector<std::string> request_ids;
};
