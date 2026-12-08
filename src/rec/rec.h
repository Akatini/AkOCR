#pragma once

#include <onnxruntime_cxx_api.h>
#include <string>
#include <vector>

class TextRecognizer {
public:
    TextRecognizer(const Ort::Env &env, const ORTCHAR_T *model_path,
                   const Ort::SessionOptions &options, const char *dict_path);

    std::string recognize(const char *image_path);

private:
    Ort::Session session_;
    std::vector<std::string> dict_;
};

/* out 至少能存放 3 * W * H 个 float，按 CHW 排列。 */
void load_image_as_tensor(const char *path, float *out, int W, int H);

