#include "engine.h"

#include <stdexcept>

#include "det/det.h"
#include "ocr.h"
#include "reading_order.h"
#include "rec/rec.h"

static Ort::SessionOptions make_rec_options(const OcrCpuOptions &cpu) {
    if (cpu.rec_workers == 0 || cpu.rec_intra_op_threads < 0) {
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
          pipeline(detector, recognizer, cpu.rec_workers) {}

    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr"};
    Ort::SessionOptions rec_options;
    TextDetector detector;
    TextRecognizer recognizer;
    OcrPipeline pipeline;
};

OcrEngine::OcrEngine(const OcrModelPaths &paths, const OcrCpuOptions &cpu)
    : impl_(std::make_unique<Impl>(paths, cpu)) {}

OcrEngine::~OcrEngine() = default;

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
