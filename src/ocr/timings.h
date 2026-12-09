#pragma once

#include <chrono>
#include <cstddef>

struct OcrStageTiming {
    std::chrono::nanoseconds elapsed{};
    std::size_t calls = 0;
};

struct OcrTimings {
    std::chrono::nanoseconds total{};
    OcrStageTiming page_detection;
    OcrStageTiming local_detection;
    OcrStageTiming recognition;
};
