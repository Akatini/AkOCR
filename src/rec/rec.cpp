#include "rec.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <fstream>

#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

TextRecognizer::TextRecognizer(const Ort::Env &env, const ORTCHAR_T *model_path,
                               const Ort::SessionOptions &options,
                               const char *dict_path)
    : session_(env, model_path, options) {
    if (session_.GetInputCount() != 1 || session_.GetOutputCount() != 1) {
        throw std::runtime_error("expected one recognition input and one output");
    }

    std::ifstream file(dict_path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(std::string("cannot open dictionary: ") + dict_path);
    }

    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        dict_.push_back(line);
    }
    if (file.bad() || dict_.empty()) {
        throw std::runtime_error(std::string("cannot read dictionary: ") + dict_path);
    }
}

std::string TextRecognizer::recognize(const char *image_path) {
    constexpr int width = 320;
    constexpr int height = 48;
    constexpr int channels = 3;

    float input_data[channels * height * width];
    load_image_as_tensor(image_path, input_data, width, height);

    const auto memory_info = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault
    );
    const int64_t input_shape[] = {1, channels, height, width};
    auto input_tensor = Ort::Value::CreateTensor<float>(
        memory_info, input_data, channels * height * width, input_shape, 4
    );

    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session_.GetInputNameAllocated(0, allocator);
    const auto output_name = session_.GetOutputNameAllocated(0, allocator);
    const char *input_names[] = {input_name.get()};
    const char *output_names[] = {output_name.get()};

    const auto outputs = session_.Run(
        Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1
    );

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
    std::size_t last = 0;

    for (std::size_t t = 0; t < time_steps; ++t) {
        const float *scores = data + t * class_count;
        std::size_t best = 0;

        for (std::size_t c = 1; c < class_count; ++c) {
            if (scores[c] > scores[best]) {
                best = c;
            }
        }

        if (best != 0 && best != last) {
            const auto index = best - 1;
            if (index >= dict_.size()) {
                throw std::runtime_error(
                    "recognition class missing from dictionary: " + std::to_string(best));
            }
            text += dict_[index];
        }

        last = best;
    }

    return text;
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

/* 读图 + 按比例缩放补边 + 归一化，HWC 转 CHW 排进 out */
void load_image_as_tensor(const char *path, float *out, int W, int H) {
    int iw, ih, ch;
    unsigned char *img = stbi_load(path, &iw, &ih, &ch, 3);
    if (!img) {
        printf("load image failed: %s\n", path);
        exit(1);
    }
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
                int pixel = img[src + c];
                if (invert) {
                    pixel = 255 - pixel;
                }
                float v = pixel / 255.0f;
                out[c * plane_size + dst] = (v - 0.5f) / 0.5f;
            }
        }
    }

    stbi_image_free(img);
}
