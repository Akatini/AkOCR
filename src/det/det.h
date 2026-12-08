#pragma once

#include <onnxruntime_cxx_api.h>

class TextDetector {
public:
    TextDetector(const Ort::Env &env, const ORTCHAR_T *model_path,
                 const Ort::SessionOptions &options);

    void print_model_info() const;

private:
    Ort::Session session_;
};

