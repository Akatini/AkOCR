#include "det.h"

#include <stdio.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "stb/stb_image.h"
#include "quad_postprocess.h"

#ifdef AK_OCR_DET_TEST
#include <windows.h>
#include <filesystem>
#include <fstream>
#include "image/crop.h"
#endif

// 计算检测模型输入尺寸：长边不超 960，宽高对齐到 32 的倍数
static void get_det_input_size(int image_width, int image_height, double resize_scale,
                               int &input_width, int &input_height) {
    constexpr int max_side = 960;
    constexpr int alignment = 32; // Det下采样倍数

    const int long_side = std::max(image_width, image_height);
    const double scale = std::min(resize_scale, static_cast<double>(max_side) / long_side);

    input_width = alignment * std::max(
        1, static_cast<int>(std::lround(image_width * scale / alignment)));
    input_height = alignment * std::max(
        1, static_cast<int>(std::lround(image_height * scale / alignment)));
}

struct DetInput {
    int image_width = 0;
    int image_height = 0;
    int width = 0;
    int height = 0;
    std::vector<float> pixels;
};

static DetInput make_det_input(const unsigned char *rgb, int image_width, int image_height,
                               double resize_scale) {
    if (!rgb || image_width <= 0 || image_height <= 0) {
        throw std::invalid_argument("invalid RGB image for detection");
    }

    constexpr int channels = 3;
    constexpr float mean[] = {0.485f, 0.456f, 0.406f};
    constexpr float stddev[] = {0.229f, 0.224f, 0.225f};

    DetInput input;
    input.image_width = image_width;
    input.image_height = image_height;
    get_det_input_size(image_width, image_height, resize_scale, input.width, input.height);
    const auto plane_size = static_cast<std::size_t>(input.width) * input.height;
    input.pixels.resize(channels * plane_size);

    for (int y = 0; y < input.height; ++y) {
        const auto sy = static_cast<std::size_t>(y) * input.image_height / input.height;
        for (int x = 0; x < input.width; ++x) {
            const auto sx = static_cast<std::size_t>(x) * input.image_width / input.width;
            const auto src = (sy * input.image_width + sx) * channels;
            const auto dst = static_cast<std::size_t>(y) * input.width + x;

            for (int c = 0; c < channels; ++c) {
                const float value = rgb[src + (2 - c)] / 255.0f; // RGB -> BGR 并归一化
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
    int width = 0;
    int height = 0;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(
        stbi_load(image_path, &width, &height, nullptr, 3), stbi_image_free);
    if (!image) {
        throw std::runtime_error(std::string("cannot load det image: ") + image_path);
    }
    return predict_rgb(image.get(), width, height, 1.0);
}

DetProbabilityMap TextDetector::predict_rgb(const unsigned char *rgb, int width, int height,
                                            double resize_scale) {
    auto input = make_det_input(rgb, width, height, resize_scale);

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
        std::vector<float>(data, data + info.GetElementCount()),
        input.image_width,
        input.image_height
    };
}

struct DetBox {
    int left;
    int top;
    int right;
    int bottom;
};

template <typename Visit>
static void visit_det_components(const DetProbabilityMap &map, float threshold, Visit visit) {
    const auto width = static_cast<std::size_t>(map.width);
    // BFS 遍历概率矩阵，找到所有概率大于阈值的连通区域
    std::vector<unsigned char> visited(map.pixels.size(), 0);
    std::vector<std::size_t> queue;

    for (std::size_t start = 0; start < map.pixels.size(); ++start) {
        if (visited[start] || map.pixels[start] < threshold) {
            continue;
        }

        const int start_x = static_cast<int>(start % width);
        const int start_y = static_cast<int>(start / width);
        DetBox box{start_x, start_y, start_x, start_y};

        queue.clear();
        queue.push_back(start);
        visited[start] = 1;

        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int x = static_cast<int>(queue[head] % width);
            const int y = static_cast<int>(queue[head] / width);

            box.left = std::min(box.left, x);
            box.top = std::min(box.top, y);
            box.right = std::max(box.right, x);
            box.bottom = std::max(box.bottom, y);

            // 检查周围 8 个位置，斜着相接的亮点也归到同一区域。
            for (int ny = std::max(0, y - 1); ny <= std::min(map.height - 1, y + 1); ++ny) {
                for (int nx = std::max(0, x - 1); nx <= std::min(map.width - 1, x + 1); ++nx) {
                    const auto next = static_cast<std::size_t>(ny) * width + nx;
                    if (!visited[next] && map.pixels[next] >= threshold) {
                        visited[next] = 1;
                        queue.push_back(next);
                    }
                }
            }
        }

        visit(box, queue);
    }
}

// 根据框体内概率统计得分
static float score_det_box(const DetProbabilityMap &map, const DetBox &box) {
    double sum = 0.0;

    // 概率图上的 right 和 bottom 包含最后一个像素。
    for (int y = box.top; y <= box.bottom; ++y) {
        const auto row = static_cast<std::size_t>(y) * map.width;
        for (int x = box.left; x <= box.right; ++x) {
            sum += map.pixels[row + x];
        }
    }

    const int box_width = box.right - box.left + 1;
    const int box_height = box.bottom - box.top + 1;
    const auto pixel_count = static_cast<std::size_t>(box_width) * box_height;
    return static_cast<float>(sum / pixel_count);
}

// 把概率矩阵中的坐标映射到原图坐标
static DetBox to_image_box(const DetBox &box, const DetProbabilityMap &map,
                           int image_width, int image_height) {
    const double scale_x = static_cast<double>(image_width) / map.width;
    const double scale_y = static_cast<double>(image_height) / map.height;

    return {
        static_cast<int>(std::floor(box.left * scale_x)),
        static_cast<int>(std::floor(box.top * scale_y)),
        std::min(image_width, static_cast<int>(std::ceil((box.right + 1) * scale_x))),
        std::min(image_height, static_cast<int>(std::ceil((box.bottom + 1) * scale_y)))
    };
}

// 框体外扩，尽量遮罩句子整体
static DetBox expand_image_box(DetBox box, int image_width, int image_height) {
    const int box_width = box.right - box.left;
    const int box_height = box.bottom - box.top;
    const int short_side = std::min(box_width, box_height);
    const double margin_ratio = 1.0 / 3.0;
    const int margin = static_cast<int>(std::ceil(short_side * margin_ratio));

    box.left = std::max(0, box.left - margin);
    box.top = std::max(0, box.top - margin);
    box.right = std::min(image_width, box.right + margin);
    box.bottom = std::min(image_height, box.bottom + margin);
    return box;
}

constexpr float pixel_threshold = 0.30f;
constexpr float box_score_threshold = 0.60f;

static std::vector<TextBox> boxes_from_map(const DetProbabilityMap &map, bool expand_boxes) {
    std::vector<TextBox> boxes;
    visit_det_components(map, pixel_threshold, [&](const DetBox &candidate, const auto &) {
        const float score = score_det_box(map, candidate);
        if (score < box_score_threshold) {
            return;
        }

        auto box = to_image_box(
            candidate, map, map.image_width, map.image_height);
        if (expand_boxes) {
            box = expand_image_box(box, map.image_width, map.image_height);
        }
        boxes.push_back({box.left, box.top, box.right, box.bottom, score});
    });

    return boxes;
}

std::vector<TextBox> TextDetector::detect(const char *image_path) {
    return boxes_from_map(predict(image_path), true);
}

std::vector<TextBox> TextDetector::detect(const unsigned char *rgb, int width, int height) {
    return boxes_from_map(predict_rgb(rgb, width, height, 1.0), true);
}

std::vector<DetectedTextRegion> TextDetector::detect_quads(const unsigned char *rgb, int width, int height) {
    const auto map = predict_rgb(rgb, width, height, 1.0);
    std::vector<DetectedTextRegion> regions;
    visit_det_components(map, pixel_threshold, [&](const DetBox &candidate, const auto &component) {
        const float score = score_det_box(map, candidate);
        const auto oriented = make_oriented_region(map, component, score >= box_score_threshold);
        if (oriented && oriented->detection.score >= box_score_threshold) {
            regions.push_back(*oriented);
            return;
        }
        if (score < box_score_threshold) {
            return;
        }
        const auto box = to_image_box(candidate, map, map.image_width, map.image_height);
        const auto crop = expand_image_box(box, map.image_width, map.image_height);
        regions.push_back({
            {box.left, box.top, box.right, box.bottom, score,
             rectangle_quad(box.left, box.top, box.right, box.bottom)},
            rectangle_quad(crop.left, crop.top, crop.right, crop.bottom)
        });
    });
    return regions;
}

std::vector<TextBox> TextDetector::detect_local(const unsigned char *rgb, int width, int height) {
    constexpr double local_scale = 3.0;
    return boxes_from_map(predict_rgb(rgb, width, height, local_scale), false);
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

int main(int argc, char **argv) try {
    const bool local = argc > 1 && std::string(argv[1]) == "--local";
    if (local && argc < 3) {
        fprintf(stderr, "usage: det_test --local <crop_image> [model_path]\n");
        return 1;
    }
    const char *image_path = local ? argv[2] : "assets/images/test.png";
    const int model_arg = local ? 3 : 1;
    wchar_t wpath[MAX_PATH];
    std::filesystem::path model_path;
    if (argc > model_arg) {
        if (MultiByteToWideChar(CP_UTF8, 0, argv[model_arg], -1, wpath, MAX_PATH) == 0) {
            fprintf(stderr, "cannot convert model path: %s\n", argv[model_arg]);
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
    TextDetector detector(env, model_path.c_str(), options);
    detector.print_model_info();

    // 读取整图或裁图，作为对应坐标下的画框底图。
    DetProbabilityMap preview{};
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> rgb(
        stbi_load(image_path, &preview.width, &preview.height, nullptr, 3),
        stbi_image_free);

    if (!rgb) {
        fprintf(stderr, "cannot load image for box preview: %s\n", image_path);
        return 1;
    }

    const auto boxes = local
        ? detector.detect_local(rgb.get(), preview.width, preview.height)
        : detector.detect(image_path);
    printf("%s: %d x %d, boxes: %zu\n",
           local ? "local det" : "det", preview.width, preview.height, boxes.size());

    const auto pixel_count = static_cast<std::size_t>(preview.width) * preview.height;
    preview.pixels.resize(pixel_count);

    for (std::size_t i = 0; i < pixel_count; ++i) {
        const std::size_t offset = i * 3;
        const float gray = (rgb.get()[offset] + rgb.get()[offset + 1] +
                            rgb.get()[offset + 2]) / 3.0f;
        const float normalized_gray = gray / 255.0f;
        preview.pixels[i] = normalized_gray * 0.5f;
    }

    // 仅在整图测试时导出裁图，保留局部测试的输入文件。
    for (std::size_t i = 0; !local && i < boxes.size(); ++i) {
        const auto &box = boxes[i];
        const auto crop = crop_rgb(rgb.get(), preview.width, preview.height,
                                box.left, box.top, box.right, box.bottom);

        DetProbabilityMap crop_preview{};
        crop_preview.width = crop.width;
        crop_preview.height = crop.height;
        crop_preview.pixels.resize(crop.pixels.size() / 3);

        for (std::size_t p = 0; p < crop_preview.pixels.size(); ++p) {
            const std::size_t offset = p * 3;
            const float gray = (crop.pixels[offset] + crop.pixels[offset + 1] +
                                crop.pixels[offset + 2]) / 3.0f;
            crop_preview.pixels[p] = gray / 255.0f;
        }

        const auto path = "bin/crop_" + std::to_string(i) + ".bmp";
        if (!save_probability_bmp(path.c_str(), crop_preview)) {
            fprintf(stderr, "cannot write crop preview: %s\n", path.c_str());
            return 1;
        }

        printf("crop %zu: %d x %d, RGB bytes: %zu\n",
            i, crop.width, crop.height, crop.pixels.size());
    }

    for (const auto &b : boxes) {
        printf("image box: [%d, %d) x [%d, %d), score=%.3f\n",
            b.left, b.right, b.top, b.bottom, b.score);

        const auto top_row = static_cast<std::size_t>(b.top) * preview.width;
        const auto bottom_row = static_cast<std::size_t>(b.bottom - 1) * preview.width;
        for (int x = b.left; x < b.right; ++x) {
            preview.pixels[top_row + x] = 1.0f;
            preview.pixels[bottom_row + x] = 1.0f;
        }

        for (int y = b.top; y < b.bottom; ++y) {
            const auto row = static_cast<std::size_t>(y) * preview.width;
            preview.pixels[row + b.left] = 1.0f;
            preview.pixels[row + b.right - 1] = 1.0f;
        }
    }

    const char *preview_path = local ? "bin/det_local_boxes.bmp" : "bin/det_boxes.bmp";
    if (!save_probability_bmp(preview_path, preview)) {
        fprintf(stderr, "cannot write det box preview: %s\n", preview_path);
        return 1;
    }

    return 0;
} catch (const std::exception &error) {
    fprintf(stderr, "det error: %s\n", error.what());
    return 1;
}
#endif

/**
 * g++ -std=c++17 '-D_stdcall=__attribute__((__stdcall__))' -DAK_OCR_DET_TEST src\det\det.cpp src\det\quad_postprocess.cpp src\image\stb_image.cpp src\image\crop.cpp src\image\text_box.cpp -o bin\det_test.exe -I src -I third_party\onnxruntime\include -I third_party -L third_party\onnxruntime\lib -lonnxruntime
 * 
 */
