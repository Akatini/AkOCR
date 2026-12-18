#pragma once

#include <cstddef>
#include <vector>

#include "image/crop.h"

struct NumberedTextCrop {
    std::size_t id;
    const RgbImage &image;
};

// 按原尺寸复制裁图。编号写在裁图外，整张拼图编码成 PNG。
std::vector<unsigned char> make_contact_sheet(const std::vector<NumberedTextCrop> &crops);
