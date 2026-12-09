#include "crop.h"

#include <cstddef>
#include <cstring>
#include <stdexcept>

RgbImage crop_rgb(const unsigned char *pixels, int image_width, int image_height,
                  int left, int top, int right, int bottom) {
    if (!pixels || left < 0 || top < 0 || right > image_width ||
        bottom > image_height || left >= right || top >= bottom) {
        throw std::invalid_argument("crop box is outside the image or empty");
    }

    constexpr std::size_t channels = 3;
    RgbImage crop{right - left, bottom - top, {}};

    const std::size_t source_row_bytes = static_cast<std::size_t>(image_width) * channels;
    const std::size_t crop_row_bytes = static_cast<std::size_t>(crop.width) * channels;
    const std::size_t left_offset = static_cast<std::size_t>(left) * channels;
    crop.pixels.resize(crop_row_bytes * crop.height); // 宽 * 高 * 通道数

    for (int y = 0; y < crop.height; ++y) {
        const std::size_t source_row = static_cast<std::size_t>(top + y) * source_row_bytes;
        const std::size_t crop_row = static_cast<std::size_t>(y) * crop_row_bytes;

        std::memcpy(crop.pixels.data() + crop_row,
                    pixels + source_row + left_offset,
                    crop_row_bytes); // 行优先，一行一行填充
    }

    return crop;
}