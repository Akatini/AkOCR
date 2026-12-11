#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

struct EncodedImage {
    std::vector<unsigned char> bytes;
    int width;
    int height;
};

EncodedImage load_encoded_image(const std::filesystem::path &path, std::size_t max_bytes);
