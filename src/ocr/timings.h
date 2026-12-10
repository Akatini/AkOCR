#pragma once

#include <chrono>
#include <cstddef>

#include "rec/timings.h"

struct OcrStageTiming {
    std::chrono::nanoseconds elapsed{};
    std::size_t calls = 0;
};

struct OcrTimings {
    std::chrono::nanoseconds total{};
    OcrStageTiming page_detection;
    OcrStageTiming local_detection;
    OcrStageTiming recognition;
    RecTimings rec_detail;
};
