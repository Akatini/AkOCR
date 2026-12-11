#pragma once

#include <cstddef>
#include <vector>

#include "image/text_box.h"

struct NumberedTextBox {
    std::size_t id;
    TextBox box;
};

// 按原尺寸复制裁图。编号写在裁图外，整张拼图编码成 PNG。
std::vector<unsigned char> make_contact_sheet(const unsigned char *rgb, int image_width,
                                              const std::vector<NumberedTextBox> &boxes);
