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
#include <fstream>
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

DetProbabilityMap TextDetector::predict(const char *image_path) {
    auto input = load_det_input(image_path);

    const auto memory_info = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault
    );
    const int64_t input_shape[] = {1, 3, input.height, input.width};
    auto input_tensor = Ort::Value::CreateTensor<float>(
        memory_info, input.pixels.data(), input.pixels.size(), input_shape, 4
    );

    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session_.GetInputNameAllocated(0, allocator);
    const auto output_name = session_.GetOutputNameAllocated(0, allocator);
    const char *input_names[] = {input_name.get()};
    const char *output_names[] = {output_name.get()};

    const auto outputs = session_.Run(
        Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1);

    const auto &output = outputs.front();
    const auto info = output.GetTensorTypeAndShapeInfo();
    const auto dims = info.GetShape();

    if (dims.size() != 4 || dims[0] != 1 || dims[1] != 1 ||
        dims[2] <= 0 || dims[3] <= 0 ||
        info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
        throw std::runtime_error("expected float det output of shape [1, 1, H, W]");
    }

    const float *data = output.GetTensorData<float>();
    return {
        static_cast<int>(dims[3]),
        static_cast<int>(dims[2]),
        std::vector<float>(data, data + info.GetElementCount())
    };
}

/** 测试用 */
#ifdef AK_OCR_DET_TEST

// 输出概率灰度图
static bool save_probability_bmp(const char *path, const DetProbabilityMap &map) {
    const unsigned row_bytes = (static_cast<unsigned>(map.width) * 3 + 3) & ~3u;
    const unsigned pixel_bytes = row_bytes * static_cast<unsigned>(map.height);

    unsigned char header[54] = {'B', 'M'};
    const auto write_u32 = [&header](int offset, unsigned value) {
        for (int i = 0; i < 4; ++i) {
            header[offset + i] = static_cast<unsigned char>(value >> (8 * i));
        }
    };

    write_u32(2, 54 + pixel_bytes);
    write_u32(10, 54);  // 像素数据起始位置
    write_u32(14, 40);  // DIB 头长度
    write_u32(18, map.width);
    write_u32(22, map.height);
    header[26] = 1;    // 色彩平面数
    header[28] = 24;   // 每像素 24 位
    write_u32(34, pixel_bytes);

    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }

    file.write(reinterpret_cast<const char *>(header), sizeof(header));
    std::vector<char> row(row_bytes, 0);

    // 正高度的 BMP 从底行开始存，每行补齐到 4 字节。
    for (int y = map.height - 1; y >= 0; --y) {
        for (int x = 0; x < map.width; ++x) {
            const float p = map.pixels[static_cast<std::size_t>(y) * map.width + x];
            const auto gray = static_cast<char>(std::clamp(p, 0.0f, 1.0f) * 255.0f + 0.5f);
            const auto offset = static_cast<std::size_t>(x) * 3;
            row[offset] = row[offset + 1] = row[offset + 2] = gray;
        }
        file.write(row.data(), row.size());
    }

    file.close();
    return static_cast<bool>(file);
}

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
    TextDetector detector(env, model_path.c_str(), options);
    detector.print_model_info();

    const auto input = load_det_input("assets/images/test.png");
    printf("image: %d x %d\n", input.image_width, input.image_height);
    printf("det input: [1, 3, %d, %d], floats: %zu\n",
       input.height, input.width, input.pixels.size());

    const auto map = detector.predict("assets/images/test.png");
    const auto [min_value, max_value] =
        std::minmax_element(map.pixels.begin(), map.pixels.end()
    );

    printf("det output shape: [1, 1, %d, %d], floats: %zu\n",
        map.height, map.width, map.pixels.size());
    printf("det values: min=%.4f, max=%.4f\n", *min_value, *max_value);
    
    if (!save_probability_bmp("bin/det_probability.bmp", map)) {
        fprintf(stderr, "cannot write det probability image\n");
        return 1;
    }

    return 0;
}
#endif

/**
 * g++ -std=c++17 '-D_stdcall=__attribute__((__stdcall__))' -DAK_OCR_DET_TEST src\det\det.cpp src\image\stb_image.cpp -o bin\det_test.exe -I third_party\onnxruntime\include -I third_party -L third_party\onnxruntime\lib -lonnxruntime
 * 
 */