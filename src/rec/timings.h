#pragma once

#include <chrono>
#include <cstddef>

struct RecTimings {
    std::chrono::nanoseconds preprocessing{};
    std::chrono::nanoseconds inference{};
    std::chrono::nanoseconds multi_window_inference{};
    std::chrono::nanoseconds decoding{};
    std::size_t inference_calls = 0;
    std::size_t multi_window_crops = 0;
};
