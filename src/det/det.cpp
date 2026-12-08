#include "det.h"

#include <stdio.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef AK_OCR_DET_TEST
#include <windows.h>
#include <filesystem>
#endif

// 计算检测模型输入尺寸：长边不超 960，宽高对齐到 32 的倍数
static void get_det_input_size(int image_width, int image_height,
                               int &input_width, int &input_height) {
    constexpr int max_side = 960;
    constexpr int alignment = 32; // Det下采样倍数

    const int long_side = std::max(image_width, image_height);
    const double scale = std::min(1.0, static_cast<double>(max_side) / long_side);

    input_width = alignment * std::max(
        1, static_cast<int>(std::lround(image_width * scale / alignment)));
    input_height = alignment * std::max(
        1, static_cast<int>(std::lround(image_height * scale / alignment)));
}

#include "stb/stb_image.h"

struct DetInput {
    int image_width = 0;
    int image_height = 0;
    int width = 0;
    int height = 0;
    std::vector<float> pixels;
};

static DetInput load_det_input(const char *image_path) {
    constexpr int channels = 3;
    constexpr float mean[] = {0.485f, 0.456f, 0.406f};
    constexpr float stddev[] = {0.229f, 0.224f, 0.225f};

    DetInput input;
    using StbImage = std::unique_ptr<unsigned char, decltype(&stbi_image_free)>;
    StbImage image(stbi_load(image_path, &input.image_width, &input.image_height,
                           nullptr, channels), stbi_image_free);

    if (!image) {
        throw std::runtime_error(std::string("cannot load det image: ") + image_path);
    }

    get_det_input_size(input.image_width, input.image_height, input.width, input.height);
    const auto plane_size = static_cast<std::size_t>(input.width) * input.height;
    input.pixels.resize(channels * plane_size);

    for (int y = 0; y < input.height; ++y) {
        const auto sy = static_cast<std::size_t>(y) * input.image_height / input.height;
        for (int x = 0; x < input.width; ++x) {
            const auto sx = static_cast<std::size_t>(x) * input.image_width / input.width;
            const auto src = (sy * input.image_width + sx) * channels;
            const auto dst = static_cast<std::size_t>(y) * input.width + x;

            for (int c = 0; c < channels; ++c) {
                const float value = image.get()[src + (2 - c)] / 255.0f; // RGB -> BGR 并归一化
                input.pixels[c * plane_size + dst] = (value - mean[c]) / stddev[c]; // 标准化后的图像数据（3 通道，BGR，0 附近的浮点）
            }
        }
    }

    return input;
}

TextDetector::TextDetector(const Ort::Env &env, const ORTCHAR_T *model_path,
                           const Ort::SessionOptions &options)
    : session_(env, model_path, options) 
{}

// 查看检测模型信息
void TextDetector::print_model_info() const {
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session_.GetInputNameAllocated(0, allocator);
    const auto output_name = session_.GetOutputNameAllocated(0, allocator);
    const auto input_type = session_.GetInputTypeInfo(0);
    const auto dims = input_type.GetTensorTypeAndShapeInfo().GetShape();

    printf("det input: %s\n", input_name.get());
    printf("det output: %s\n", output_name.get());

    if (dims.size() == 4) {
        printf("det input shape: [%lld, %lld, %lld, %lld]\n",
               static_cast<long long>(dims[0]), static_cast<long long>(dims[1]),
               static_cast<long long>(dims[2]), static_cast<long long>(dims[3]));
    } else {
        printf("det input rank: %zu\n", dims.size());
    }
}



#ifdef AK_OCR_DET_TEST
int main(int argc, char **argv) {
    wchar_t wpath[MAX_PATH];
    std::filesystem::path model_path;
    if (argc > 1) {
        if (MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, wpath, MAX_PATH) == 0) {
            fprintf(stderr, "cannot convert model path: %s\n", argv[1]);
            return 1;
        }
        model_path = wpath;
    } else {
        const DWORD length = GetModuleFileNameW(nullptr, wpath, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) {
            fprintf(stderr, "cannot determine executable path\n");
            return 1;
        }
        model_path = std::filesystem::path(wpath).parent_path().parent_path()
            / "assets" / "models" / "PP-OCRv5_server_det_infer.onnx";
    }

    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "det");
    Ort::SessionOptions options;
    const Ort::Session session(env, model_path.c_str(), options);
    const TextDetector detector(env, model_path.c_str(), options);
    detector.print_model_info();

    const auto input = load_det_input("assets/images/test.png");
    printf("image: %d x %d\n", input.image_width, input.image_height);
    printf("det input: [1, 3, %d, %d], floats: %zu\n",
       input.height, input.width, input.pixels.size());

    return 0;
}
#endif

/**
 * g++ -std=c++17 '-D_stdcall=__attribute__((__stdcall__))' -DAK_OCR_DET_TEST src\det\det.cpp src\image\stb_image.cpp -o bin\det_test.exe -I third_party\onnxruntime\include -I third_party -L third_party\onnxruntime\lib -lonnxruntime
 * 
 */