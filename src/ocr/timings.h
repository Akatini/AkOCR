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
    std::chrono::nanoseconds recognition_wall{};
    // 多线程时，此处累计所有裁图的耗时。
    OcrStageTiming recognition;
    RecTimings rec_detail;
    OcrStageTiming remote_request;
};
