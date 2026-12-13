#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include "crop.h"

struct EncodedImage {
    std::vector<unsigned char> bytes;
    int width;
    int height;
};

EncodedImage load_encoded_image(const std::filesystem::path &path, std::size_t max_bytes);
RgbImage load_rgb_image(const std::filesystem::path &path);
