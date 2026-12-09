#pragma once

#include <vector>

struct RgbImage {
    int width;
    int height;
    std::vector<unsigned char> pixels;
};

// 原图是紧密排列的 RGB，每个像素占 3 字节。
RgbImage crop_rgb(const unsigned char *pixels, int image_width, int image_height,
                  int left, int top, int right, int bottom);