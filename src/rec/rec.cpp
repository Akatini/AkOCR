#include "rec.h"
#include "timings.h"

#include <algorithm>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>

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


constexpr int rec_width = 320;
constexpr int rec_height = 48;
constexpr int rec_channels = 3;
constexpr std::size_t rec_plane_size = rec_width * rec_height;
constexpr std::size_t rec_input_size = rec_channels * rec_plane_size;

struct RecResize {
    std::size_t width;
    int height;
    bool invert;
};

class RecTimer {
public:
    explicit RecTimer(std::chrono::nanoseconds *elapsed)
        : elapsed_(elapsed), start_(elapsed ? Clock::now() : Clock::time_point{}) {}

    ~RecTimer() {
        if (elapsed_) {
            *elapsed_ += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_);
        }
    }

private:
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds *elapsed_;
    Clock::time_point start_;
};

static bool has_dark_border(const unsigned char *img, int w, int h);
static void rgb_as_tensor(const unsigned char *img, int iw, int ih, float *out,
                          const RecResize &resize, std::size_t window_left);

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
                                                       int image_width, int image_height,
                                                       RecTimings *timings) {
    // 基本参数校验：识别接口要求合法的三通道 RGB 图像。
    if (!rgb || image_width <= 0 || image_height <= 0) {
        throw std::invalid_argument("invalid RGB image for recognition");
    }

    const auto scaled_width = (static_cast<std::size_t>(image_width) * rec_height +
                               image_height - 1) / image_height;
    const bool invert = [&] {
        const RecTimer timer(timings ? &timings->preprocessing : nullptr);
        return has_dark_border(rgb, image_width, image_height);
    }();
    float input_data[rec_input_size];
    const auto prepare_window = [&](const RecResize &resize, std::size_t window_left) {
        const RecTimer timer(timings ? &timings->preprocessing : nullptr);
        rgb_as_tensor(rgb, image_width, image_height, input_data, resize, window_left);
    };

    if (scaled_width <= rec_width) {
        const double scale = static_cast<double>(rec_height) / image_height;
        const auto resized_width = std::max<std::size_t>(1, image_width * scale + 0.5);
        prepare_window({resized_width, rec_height, invert}, 0);
        return decode_frames(infer_window(input_data, timings), timings);
    }

    // 所有窗口共用高 48 的等比缩放坐标，按模型的帧步长移动。
    const auto initial_inference_time = timings ? timings->inference : std::chrono::nanoseconds{};
    const RecResize resize{scaled_width, rec_height, invert};
    prepare_window(resize, 0);
    auto frames = infer_window(input_data, timings);
    const std::size_t window_steps = frames.size();
    if (window_steps < 4 || rec_width % window_steps != 0) {
        throw std::runtime_error("cannot align recognition frames with the input window");
    }

    const std::size_t frame_stride = rec_width / window_steps;
    const std::size_t line_steps = (scaled_width + frame_stride - 1) / frame_stride;
    const std::size_t last_window = line_steps - window_steps;
    const std::size_t window_step = window_steps - window_steps / 4;
    std::vector<FramePrediction> line_frames;
    line_frames.reserve(line_steps);

    for (std::size_t window_start = 0; window_start < last_window;) {
        const std::size_t next_start = std::min(window_start + window_step, last_window);
        prepare_window(resize, next_start * frame_stride);
        auto next_frames = infer_window(input_data, timings);
        if (next_frames.size() != window_steps) {
            throw std::runtime_error("inconsistent recognition frame count across windows");
        }

        const RecTimer timer(timings ? &timings->decoding : nullptr);
        // 在重叠区中间交接，让每一帧来自离窗口边缘更远的一侧。
        const std::size_t overlap = window_start + window_steps - next_start;
        const std::size_t cut = next_start + overlap / 2;
        line_frames.insert(line_frames.end(), frames.begin() + (line_frames.size() - window_start),
                           frames.begin() + (cut - window_start));
        frames = std::move(next_frames);
        window_start = next_start;
    }

    {
        const RecTimer timer(timings ? &timings->decoding : nullptr);
        line_frames.insert(line_frames.end(), frames.begin() + (line_frames.size() - last_window),
                           frames.end());
    }
    if (timings) {
        ++timings->multi_window_crops;
        timings->multi_window_inference += timings->inference - initial_inference_time;
    }
    return decode_frames(line_frames, timings);
}

std::vector<TextRecognizer::FramePrediction> TextRecognizer::infer_window(float *input_data,
                                                                         RecTimings *timings) {

    // 创建 CPU 输入 tensor。input_data 在本次 Run 调用期间保持有效。
    const auto memory_info = Ort::MemoryInfo::CreateCpu(
        OrtArenaAllocator, OrtMemTypeDefault
    );
    const int64_t input_shape[] = {1, rec_channels, rec_height, rec_width};
    auto input_tensor = Ort::Value::CreateTensor<float>(
        memory_info, input_data, rec_input_size, input_shape, 4
    );

    // ONNX Runtime 需要输入输出名称；名称由 allocator 管理生命周期。
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session_.GetInputNameAllocated(0, allocator);
    const auto output_name = session_.GetOutputNameAllocated(0, allocator);
    const char *input_names[] = {input_name.get()};
    const char *output_names[] = {output_name.get()};

    const auto outputs = [&] {
        const RecTimer timer(timings ? &timings->inference : nullptr);
        return session_.Run(Ort::RunOptions{nullptr}, input_names, &input_tensor, 1, output_names, 1);
    }();
    if (timings) {
        ++timings->inference_calls;
    }

    const RecTimer timer(timings ? &timings->decoding : nullptr);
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

    // 重叠位置只会选择一个窗口的帧，先保留每帧的最佳类别和分数即可。
    std::vector<FramePrediction> frames;
    frames.reserve(time_steps);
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

        frames.push_back({best, scores[best]});
    }
    return frames;
}

RecognitionResult TextRecognizer::decode_frames(const std::vector<FramePrediction> &frames,
                                                RecTimings *timings) const {
    const RecTimer timer(timings ? &timings->decoding : nullptr);
    std::string text;
    double score_sum = 0.0;
    std::size_t emitted_count = 0;
    std::size_t last = 0;

    for (const auto &frame : frames) {
        const auto best = frame.label;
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
            score_sum += frame.score;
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
static bool has_dark_border(const unsigned char *img, int w, int h) {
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
static void rgb_as_tensor(const unsigned char *img, int iw, int ih, float *out,
                          const RecResize &resize, std::size_t window_left) {
    const auto visible_width = std::min<std::size_t>(rec_width, resize.width - window_left);
    const int top = (rec_height - resize.height) / 2;

    std::fill_n(out, rec_input_size, 0.0f);
    for (int y = 0; y < resize.height; ++y) {
        const auto sy = static_cast<std::size_t>(y) * ih / resize.height;
        for (std::size_t x = 0; x < visible_width; ++x) {
            const auto sx = (window_left + x) * iw / resize.width;
            size_t src = ((size_t)sy * iw + sx) * 3;
            size_t dst = (size_t)(top + y) * rec_width + x;

            for (int c = 0; c < rec_channels; ++c) {
                int pixel = img[src + c]; // RGB
                if (resize.invert) {
                    pixel = 255 - pixel;
                }
                float v = pixel / 255.0f;
                out[c * rec_plane_size + dst] = (v - 0.5f) / 0.5f;
            }
        }
    }
}
