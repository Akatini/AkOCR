#pragma once

#include <onnxruntime_cxx_api.h>

struct DetProbabilityMap {
    int width;
    int height;
    std::vector<float> pixels; // 概率矩阵
};

class TextDetector {
public:
    TextDetector(const Ort::Env &env, const ORTCHAR_T *model_path,
                 const Ort::SessionOptions &options);

    void print_model_info() const;
    DetProbabilityMap predict(const char *image_path);

private:
    Ort::Session session_;
};

