#include "rec.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <fstream>
#include <memory>
#include <stdexcept>

#include "stb/stb_image.h"


TextRecognizer::TextRecognizer(const Ort::Env &env, const ORTCHAR_T *model_path,
                               const Ort::SessionOptions &options,
                               const std::filesystem::path &dict_path)
    : session_(env, model_path, options) {
    if (session_.GetInputCount() != 1 || session_.GetOutputCount() != 1) {
        throw std::runtime_error("expected one recognition input and one output");
    }

    std::ifstream file(dict_path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open dictionary: " + dict_path.u8string());
    }

    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        dict_.push_back(line);
    }
    if (file.bad() || dict_.empty()) {
        throw std::runtime_error("cannot read dictionary: " + dict_path.u8string());
    }

    dict_.push_back(" ");  // 最后一个识别类别对应半角空格
}


static void rgb_as_tensor(const unsigned char *img, int iw, int ih,
                          float *out, int W, int H);

std::string TextRecognizer::recognize(const char *image_path) {
    int width = 0;
    int height = 0;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(
        stbi_load(image_path, &width, &height, nullptr, 3),
        stbi_image_free);

    if (!image) {
        throw std::runtime_error(std::string("cannot load rec image: ") + image_path);
    }

    return recognize(image.get(), width, height);
}

std::string TextRecognizer::recognize(const unsigned char *rgb,
                                      int image_width, int image_height) {
    return recognize_with_score(rgb, image_width, image_height).text;
}

RecognitionResult TextRecognizer::recognize_with_score(const unsigned char *rgb,
                                      int image_width, int image_height) {
    // 基本参数校验：识别接口要求合法的三通道 RGB 图像。
    if (!rgb || image_width <= 0 || image_height <= 0) {
        throw std::invalid_argument("invalid RGB image for recognition");
    }

    // 识别模型的固定输入尺寸：NCHW = [1, 3, 48, 320]。
    // rgb_as_tensor 负责缩放、居中补边、归一化以及 HWC -> CHW 转换。
    constexpr int width = 320;
    constexpr int height = 48;
    constexpr int channels = 3;

    float input_data[channels * height * width];
    rgb_as_tensor(rgb, image_width, image_height, input_data, width, height);

    // 创建 CPU 输入 tensor。input_data 在本次 Run 调用期间保持有效。
    const auto memory_info = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault
    );
    const int64_t input_shape[] = {1, channels, height, width};
    auto input_tensor = Ort::Value::CreateTensor<float>(
        memory_info, input_data, channels * height * width, input_shape, 4
    );

    // ONNX Runtime 需要输入输出名称；名称由 allocator 管理生命周期。
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session_.GetInputNameAllocated(0, allocator);
    const auto output_name = session_.GetOutputNameAllocated(0, allocator);
    const char *input_names[] = {input_name.get()};
    const char *output_names[] = {output_name.get()};

    const auto outputs = session_.Run(
        Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1
    );

    // 识别模型的输出应为 [1, T, C]：
    // T 表示时间步/序列长度，C 表示字符类别数（包含 CTC blank）。
    const auto &output = outputs.front();
    const auto output_info = output.GetTensorTypeAndShapeInfo();
    const auto dims = output_info.GetShape();
    if (dims.size() != 3 || dims[0] != 1 || dims[1] <= 0 || dims[2] <= 0 ||
        output_info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
        throw std::runtime_error("expected recognition output of shape [1, T, C] with float data");
    }

    const float *data = output.GetTensorData<float>();
    const auto time_steps = static_cast<std::size_t>(dims[1]);
    const auto class_count = static_cast<std::size_t>(dims[2]);

    std::string text;
    double score_sum = 0.0;
    std::size_t emitted_count = 0;

    // CTC 贪心解码时，需要和“上一时间步的原始 argmax 标签”比较，
    // 而不是和“上一次实际追加的字符”比较。last 包含 blank 标签 0。
    std::size_t last = 0;

    for (std::size_t t = 0; t < time_steps; ++t) {
        const float *scores = data + t * class_count;

        // CTC 解码只需要每帧的 argmax；无需先做 softmax，
        // 因为 softmax 不改变每一帧最大值对应的类别。
        std::size_t best = 0;
        for (std::size_t c = 1; c < class_count; ++c) {
            if (scores[c] > scores[best]) {
                best = c;
            }
        }

        // CTC greedy 解码规则：
        // 1. 合并连续相同的原始标签；
        // 2. 删除 blank（类别 0）。
        //
        // 因此只有“当前帧不是 blank”且“当前标签不同于上一帧标签”时才输出。
        // 若相同字符中间夹了 blank，例如 A blank A，则上一帧标签为 blank，
        // 后一个 A 会再次被输出，符合 CTC 规则。
        if (best != 0 && best != last) {
            const auto index = best - 1;
            if (index >= dict_.size()) {
                throw std::runtime_error(
                    "recognition class missing from dictionary: " + std::to_string(best));
            }
            text += dict_[index];
            score_sum += scores[best];
            ++emitted_count;
        }

        // 保存本帧原始 argmax（包括 blank），供下一帧做连续标签合并。
        last = best;
    }

    const float mean_score = emitted_count > 0
                            ? static_cast<float>(score_sum / emitted_count)
                            : 0.0f;

    return {text, mean_score};
}

/** 缩放并反色 */
static int rgb_luma(const unsigned char *pixel) {
    return (77 * pixel[0] + 150 * pixel[1] + 29 * pixel[2]) / 256;
}

/* 判断边框是否偏暗（黑底白字），是则返回 1 */
static int has_dark_border(const unsigned char *img, int w, int h) {
    unsigned long long sum = 0;
    size_t stride = (size_t)w * 3;

    for (int x = 0; x < w; x++) {
        size_t col = (size_t)x * 3;
        sum += rgb_luma(img + col);
        sum += rgb_luma(img + (size_t)(h - 1) * stride + col);
    }

    for (int y = 0; y < h; y++) {
        const unsigned char *row = img + (size_t)y * stride;
        sum += rgb_luma(row);
        sum += rgb_luma(row + stride - 3);
    }

    return sum < 128ULL * (2ULL * w + 2ULL * h);
}


/* 按比例缩放补边 + 归一化，HWC 转 CHW 排进 out */
static void rgb_as_tensor(const unsigned char *img, int iw, int ih,
                          float *out, int W, int H) {
    int invert = has_dark_border(img, iw, ih);

    double scale_w = (double)W / iw;
    double scale_h = (double)H / ih;
    double scale = scale_w < scale_h ? scale_w : scale_h;

    int resized_w = (int)(iw * scale + 0.5);
    int resized_h = (int)(ih * scale + 0.5);
    if (resized_w < 1) resized_w = 1;
    if (resized_h < 1) resized_h = 1;

    int top = (H - resized_h) / 2;
    size_t plane_size = (size_t)H * W;

    for (size_t i = 0; i < 3 * plane_size; i++) {
        out[i] = 0.0f;
    }
    // 上下居中填充、左对齐，剩余填 0（黑），与训练一致
    for (int y = 0; y < resized_h; y++) {
        int sy = (int)((size_t)y * ih / resized_h);
        for (int x = 0; x < resized_w; x++) {
            int sx = (int)((size_t)x * iw / resized_w);
            size_t src = ((size_t)sy * iw + sx) * 3;
            size_t dst = (size_t)(top + y) * W + x;

            for (int c = 0; c < 3; c++) {
                int pixel = img[src + c]; // RGB
                if (invert) {
                    pixel = 255 - pixel;
                }
                float v = pixel / 255.0f;
                out[c * plane_size + dst] = (v - 0.5f) / 0.5f;
            }
        }
    }
}
