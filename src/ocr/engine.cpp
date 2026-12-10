#include "engine.h"

#include <algorithm>
#include <stdexcept>
#include <thread>

#include "det/det.h"
#include "ocr.h"
#include "reading_order.h"
#include "rec/rec.h"

#ifdef _WIN32
#include <windows.h>
#endif

static unsigned available_logical_cpus() {
#ifdef _WIN32
    DWORD_PTR process_mask = 0;
    DWORD_PTR system_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) && process_mask != 0) {
        unsigned count = 0;
        while (process_mask != 0) {
            process_mask &= process_mask - 1; // 每次去掉一个可用 CPU 对应的位
            ++count;
        }
        return count;
    }
#endif
    return std::thread::hardware_concurrency();
}

static Ort::SessionOptions make_rec_options(const OcrCpuOptions &cpu) {
    if (cpu.rec_intra_op_threads < 0) {
        throw std::invalid_argument("invalid CPU recognition thread settings");
    }
    Ort::SessionOptions options;
    if (cpu.rec_intra_op_threads != 0) {
        options.SetIntraOpNumThreads(cpu.rec_intra_op_threads);
    }
    return options;
}

struct OcrEngine::Impl {
    Impl(const OcrModelPaths &paths, const OcrCpuOptions &cpu)
        : rec_options(make_rec_options(cpu)),
          detector(env, paths.detector.c_str(), Ort::SessionOptions{}),
          recognizer(env, paths.recognizer.c_str(), rec_options, paths.dictionary),
          pipeline(detector, recognizer, cpu.rec_workers == 0
              ? std::clamp(available_logical_cpus() / 4, 1u, 4u)
              : cpu.rec_workers) {}

    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr"};
    Ort::SessionOptions rec_options;
    TextDetector detector;
    TextRecognizer recognizer;
    OcrPipeline pipeline;
};

OcrEngine::OcrEngine(const OcrModelPaths &paths, const OcrCpuOptions &cpu)
    : impl_(std::make_unique<Impl>(paths, cpu)) {}

OcrEngine::~OcrEngine() = default;

std::size_t OcrEngine::rec_worker_count() const noexcept {
    return impl_->pipeline.rec_worker_count();
}

OcrResult OcrEngine::recognize(const std::filesystem::path &image_path) {
    return recognize_impl(image_path, nullptr);
}

OcrResult OcrEngine::recognize(const std::filesystem::path &image_path, OcrTimings &timings) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    OcrTimings measured;
    auto result = recognize_impl(image_path, &measured);
    measured.total = Clock::now() - start;
    timings = measured;
    return result;
}

OcrResult OcrEngine::recognize_impl(const std::filesystem::path &image_path, OcrTimings *timings) {
    OcrResult result;
    result.page = impl_->pipeline.recognize_image(image_path, timings);
    result.lines = reading_order(result.page);
    result.text = join_text_lines(result.page, result.lines);
    return result;
}
