#include "engine.h"

#include "det/det.h"
#include "ocr.h"
#include "reading_order.h"
#include "rec/rec.h"

struct OcrEngine::Impl {
    explicit Impl(const OcrModelPaths &paths)
        : detector(env, paths.detector.c_str(), options),
          recognizer(env, paths.recognizer.c_str(), options, paths.dictionary),
          pipeline(detector, recognizer) {}

    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr"};
    Ort::SessionOptions options;
    TextDetector detector;
    TextRecognizer recognizer;
    OcrPipeline pipeline;
};

OcrEngine::OcrEngine(const OcrModelPaths &paths)
    : impl_(std::make_unique<Impl>(paths)) {}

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
