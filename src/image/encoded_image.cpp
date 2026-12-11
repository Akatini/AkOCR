#include "encoded_image.h"

#include <fstream>
#include <limits>
#include <stdexcept>

#include "stb/stb_image.h"

EncodedImage load_encoded_image(const std::filesystem::path &path, std::size_t max_bytes) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw std::runtime_error("cannot open OCR image: " + path.u8string());
    }
    const auto size = static_cast<std::streamoff>(file.tellg());
    if (size <= 0 || size > std::numeric_limits<int>::max() || static_cast<std::size_t>(size) > max_bytes) {
        throw std::runtime_error("OCR image is empty or exceeds the upload limit: " + path.u8string());
    }
    EncodedImage image{};
    image.bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(image.bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("cannot read OCR image: " + path.u8string());
    }
    if (!stbi_info_from_memory(image.bytes.data(), static_cast<int>(size), &image.width, &image.height, nullptr)) {
        throw std::runtime_error("cannot determine OCR image dimensions: " + path.u8string());
    }
    return image;
}
