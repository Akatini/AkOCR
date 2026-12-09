#pragma once

#include <onnxruntime_cxx_api.h>
#include <vector>

struct DetProbabilityMap {
    int width;
    int height;
    std::vector<float> pixels; // 概率矩阵
    int image_width; // 原图宽度
    int image_height; // 原图高度
};

struct TextBox {
    int left;
    int top;
    int right;   // 不包含
    int bottom;  // 不包含
    float score;
};

class TextDetector {
public:
    TextDetector(const Ort::Env &env, const ORTCHAR_T *model_path,
                 const Ort::SessionOptions &options);

    void print_model_info() const;
    // 推理并返回概率矩阵
    DetProbabilityMap predict(const char *image_path);
    // 推理并返回文本框
    std::vector<TextBox> detect(const char *image_path);

    // 放大紧密排列的 RGB 裁图进行检测，返回裁图坐标下外扩前的框。
    std::vector<TextBox> detect_local(const unsigned char *rgb, int width, int height);

private:
    DetProbabilityMap predict_rgb(const unsigned char *rgb, int width, int height,
                                  double resize_scale);
    Ort::Session session_;
};

