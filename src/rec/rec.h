#pragma once

#include <onnxruntime_cxx_api.h>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

struct RecTimings;

struct RecognitionResult {
    std::string text;
    float score;
};

class TextRecognizer {
public:
    TextRecognizer(const Ort::Env &env, const ORTCHAR_T *model_path,
                   const Ort::SessionOptions &options, const std::filesystem::path &dict_path);

    // 通过图片路径识别并返回纯文本。
    std::string recognize(const char *image_path);

    // 通过 RGB 图像数据识别并返回纯文本。
    std::string recognize(const unsigned char *rgb, int image_width, int image_height);
    
    // 通过 RGB 图像数据识别并返回带置信度的结果。
    RecognitionResult recognize_with_score(const unsigned char *rgb,
                                           int image_width, int image_height,
                                           RecTimings *timings = nullptr);

private:
    struct FramePrediction {
        std::size_t label;
        float score;
    };

    std::vector<FramePrediction> infer_window(float *input_data, RecTimings *timings);
    RecognitionResult decode_frames(const std::vector<FramePrediction> &frames,
                                    RecTimings *timings) const;

    Ort::Session session_;
    std::vector<std::string> dict_;
};

/* out 至少能存放 3 * W * H 个 float，按 CHW 排列。 */
void load_image_as_tensor(const char *path, float *out, int W, int H);

