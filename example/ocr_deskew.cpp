#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <vector>

#include "det/det.h"
#include "image/crop.h"
#include "image/encoded_image.h"
#include "stb/stb_image.h"

namespace {

using Color = std::array<unsigned char, 3>;

Color background_from_corners(const RgbImage &image) {
    std::array<std::vector<unsigned char>, 3> samples;
    const int side = std::min({8, image.width, image.height});
    for (int top : {0, image.height - side}) {
        for (int left : {0, image.width - side}) {
            for (int y = top; y < top + side; ++y) {
                for (int x = left; x < left + side; ++x) {
                    const auto offset = (static_cast<std::size_t>(y) * image.width + x) * 3;
                    for (int c = 0; c < 3; ++c) {
                        samples[c].push_back(image.pixels[offset + c]);
                    }
                }
            }
        }
    }
    Color background{};
    for (int c = 0; c < 3; ++c) {
        auto &channel = samples[c];
        const auto middle = channel.begin() + channel.size() / 2;
        std::nth_element(channel.begin(), middle, channel.end());
        background[c] = *middle;
    }
    return background;
}

struct Point {
    double x;
    double y;
};

constexpr double radians_per_degree = 3.14159265358979323846 / 180.0;

double estimate_skew(const RgbImage &image, const Color &background) {
    const double center_x = (image.width - 1) / 2.0;
    const double center_y = (image.height - 1) / 2.0;
    std::vector<Point> foreground;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const auto offset = (static_cast<std::size_t>(y) * image.width + x) * 3;
            int contrast = 0;
            for (int c = 0; c < 3; ++c) {
                contrast = std::max(contrast, std::abs(image.pixels[offset + c] - background[c]));
            }
            if (contrast >= 65) {
                foreground.push_back({x - center_x, y - center_y});
            }
        }
    }
    if (foreground.size() < 40 || foreground.size() > image.pixels.size() / 9) {
        return 0.0;
    }

    const int offset = static_cast<int>(std::ceil(std::hypot(center_x, center_y))) + 2;
    std::vector<double> rows(2 * offset + 1);
    const auto concentration = [&](double angle) {
        std::fill(rows.begin(), rows.end(), 0.0);
        const double cosine = std::cos(angle * radians_per_degree);
        const double sine = std::sin(angle * radians_per_degree);
        for (const auto &point : foreground) {
            const double row = offset + point.x * sine + point.y * cosine;
            const int index = static_cast<int>(row);
            const double fraction = row - index;
            rows[index] += 1.0 - fraction;
            rows[index + 1] += fraction;
        }
        double score = 0;
        for (double count : rows) {
            score += count * count;
        }
        return score;
    };

    const double original_score = concentration(0);
    double best_score = original_score;
    double best_angle = 0;
    const auto try_angle = [&](double angle) {
        const double score = concentration(angle);
        if (score > best_score) {
            best_score = score;
            best_angle = angle;
        }
    };
    // 先粗扫，再在峰值附近细扫。至少有明显改善才应用旋转。
    for (int angle = -20; angle <= 20; ++angle) {
        try_angle(angle);
    }
    const double coarse = best_angle;
    for (int step = -10; step <= 10; ++step) {
        try_angle(std::clamp(coarse + step * 0.1, -20.0, 20.0));
    }
    return std::abs(best_angle) >= 0.5 && best_score > original_score * 1.05 ? best_angle : 0.0;
}

RgbImage straighten(const RgbImage &source, const Color &background, double angle) {
    if (angle == 0) {
        return source;
    }
    const double cosine = std::cos(angle * radians_per_degree);
    const double sine = std::sin(angle * radians_per_degree);
    const int width = static_cast<int>(std::ceil(source.width * cosine + source.height * std::abs(sine)));
    const int height = static_cast<int>(std::ceil(source.width * std::abs(sine) + source.height * cosine));
    RgbImage result{width, height, std::vector<unsigned char>(static_cast<std::size_t>(width) * height * 3)};
    const auto sample = [&](int x, int y, int channel) {
        if (x < 0 || x >= source.width || y < 0 || y >= source.height) {
            return background[channel];
        }
        return source.pixels[(static_cast<std::size_t>(y) * source.width + x) * 3 + channel];
    };
    for (int y = 0; y < height; ++y) {
        const double dy = y - (height - 1) / 2.0;
        for (int x = 0; x < width; ++x) {
            const double dx = x - (width - 1) / 2.0;
            // 从校正图逆映射到原图，再做双线性采样。
            const double sx = (source.width - 1) / 2.0 + dx * cosine + dy * sine;
            const double sy = (source.height - 1) / 2.0 - dx * sine + dy * cosine;
            const int x0 = static_cast<int>(std::floor(sx));
            const int y0 = static_cast<int>(std::floor(sy));
            const double wx = sx - x0;
            const double wy = sy - y0;
            const auto offset = (static_cast<std::size_t>(y) * width + x) * 3;
            for (int c = 0; c < 3; ++c) {
                const double top = (1 - wx) * sample(x0, y0, c) + wx * sample(x0 + 1, y0, c);
                const double bottom = (1 - wx) * sample(x0, y0 + 1, c) + wx * sample(x0 + 1, y0 + 1, c);
                result.pixels[offset + c] = static_cast<unsigned char>(std::lround((1 - wy) * top + wy * bottom));
            }
        }
    }
    return result;
}

void save_bmp(const std::filesystem::path &path, const RgbImage &image) {
    const std::uint32_t stride = (static_cast<std::uint32_t>(image.width) * 3u + 3u) & ~3u;
    const std::uint32_t size = stride * image.height;
    std::array<unsigned char, 54> header{'B', 'M'};
    const auto write_u32 = [&](int offset, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            header[offset + i] = static_cast<unsigned char>(value >> (8 * i));
        }
    };
    write_u32(2, 54 + size);
    write_u32(10, 54);
    write_u32(14, 40);
    write_u32(18, image.width);
    write_u32(22, image.height);
    header[26] = 1;
    header[28] = 24;
    write_u32(34, size);
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(header.data()), header.size());
    std::vector<unsigned char> row(stride);
    for (int y = image.height - 1; y >= 0; --y) {
        for (int x = 0; x < image.width; ++x) {
            const auto source = (static_cast<std::size_t>(y) * image.width + x) * 3;
            row[x * 3] = image.pixels[source + 2];
            row[x * 3 + 1] = image.pixels[source + 1];
            row[x * 3 + 2] = image.pixels[source];
        }
        file.write(reinterpret_cast<const char *>(row.data()), row.size());
    }
    file.close();
    if (!file) {
        throw std::runtime_error("cannot write image: " + path.u8string());
    }
}

void draw_boxes(RgbImage &image, const std::vector<TextBox> &boxes) {
    const auto draw = [&](int x, int y) {
        const auto i = (static_cast<std::size_t>(y) * image.width + x) * 3;
        image.pixels[i] = 195;
        image.pixels[i + 1] = 34;
        image.pixels[i + 2] = 97;
    };
    for (const auto &b : boxes) {
        if (b.left >= b.right || b.top >= b.bottom) {
            continue;
        }
        for (int x = b.left; x < b.right; ++x) {
            draw(x, b.top);
            draw(x, b.bottom - 1);
        }
        for (int y = b.top; y < b.bottom; ++y) {
            draw(b.left, y);
            draw(b.right - 1, y);
        }
    }
}

} // namespace

int main(int argc, char **argv) try {
    if (argc != 3) {
        throw std::invalid_argument("usage: ocr_deskew_example <image> <output_directory>");
    }
    wchar_t executable[MAX_PATH];
    const auto length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        throw std::runtime_error("cannot determine project directory");
    }
    const auto root = std::filesystem::path(executable).parent_path().parent_path();
    const auto model = root / "assets" / "models" / "PP-OCRv5_server_det_infer.onnx";
    const std::filesystem::path output(argv[2]);
    const auto encoded = load_encoded_image(argv[1], 32 * 1024 * 1024);
    if (encoded.width > 4096 || encoded.height > 4096) {
        throw std::invalid_argument("deskew example accepts images up to 4096 pixels per side");
    }
    int width = 0;
    int height = 0;
    const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> rgb(
        stbi_load_from_memory(encoded.bytes.data(), static_cast<int>(encoded.bytes.size()), &width, &height,
                              nullptr, 3), stbi_image_free);
    if (!rgb) {
        throw std::runtime_error("cannot decode input image");
    }
    const auto pixel_bytes = static_cast<std::size_t>(width) * height * 3;
    const RgbImage image{width, height, {rgb.get(), rgb.get() + pixel_bytes}};
    const auto background = background_from_corners(image);
    const double angle = estimate_skew(image, background);
    auto corrected = straighten(image, background, angle);

    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "deskew_example");
    TextDetector detector(env, model.c_str(), Ort::SessionOptions{});
    const auto before = detector.detect(image.pixels.data(), image.width, image.height);
    const auto after = angle == 0 ? before :
        detector.detect(corrected.pixels.data(), corrected.width, corrected.height);
    std::filesystem::create_directories(output);
    save_bmp(output / "corrected.bmp", corrected);
    draw_boxes(corrected, after);
    save_bmp(output / "detected.bmp", corrected);
    std::printf("Estimated skew: %.1f deg\n", angle);
    std::printf("Input: %d x %d, corrected: %d x %d\n", width, height, corrected.width, corrected.height);
    std::printf("Detection boxes: %zu before, %zu after\n", before.size(), after.size());
    for (const auto &box : after) {
        std::printf("  [%d, %d) x [%d, %d), score=%.3f\n", box.left, box.right, box.top, box.bottom, box.score);
    }
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "Deskew example error: %s\n", error.what());
    return 1;
}
