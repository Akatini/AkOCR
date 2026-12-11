#include "text_box.h"

#include <algorithm>
#include <cmath>

TextBox TextBox::from_quad(const TextQuad &quad, float score) noexcept {
    double left = quad.front().x;
    double top = quad.front().y;
    double right = left;
    double bottom = top;
    for (const auto &point : quad) {
        left = std::min(left, point.x);
        top = std::min(top, point.y);
        right = std::max(right, point.x);
        bottom = std::max(bottom, point.y);
    }
    return {static_cast<int>(std::floor(left)), static_cast<int>(std::floor(top)),
            static_cast<int>(std::ceil(right)), static_cast<int>(std::ceil(bottom)), score, quad};
}
