#include "engine.h"

#include <utility>

#include "local_backend.h"
#include "multimodal/ocr_backend.h"
#include "reading_order.h"
#include "tencent/ocr_backend.h"

struct OcrEngine::Impl {
    std::unique_ptr<OcrBackend> backend;
    OcrDeviceInfo device;
    std::size_t rec_workers;
};

OcrEngine OcrEngine::local(const OcrModelPaths &paths, const OcrCpuOptions &cpu,
                          const OcrDeviceOptions &device) {
    auto local = create_local_ocr_backend(paths, cpu, device);
    return OcrEngine(std::make_unique<Impl>(Impl{
        std::move(local.backend), std::move(local.device), local.rec_workers
    }));
}

OcrEngine OcrEngine::tencent_cloud(const TencentOcrConfig &config,
                                   const TencentOcrProviderConfig &provider) {
    return OcrEngine(std::make_unique<Impl>(Impl{
        std::make_unique<TencentOcrBackend>(config, provider),
        {OcrExecutionProvider::remote, -1, "Tencent Cloud OCR"}, 0
    }));
}

OcrEngine OcrEngine::multimodal(const MultimodalOcrConfig &config, const MultimodalOcrProviderConfig &provider) {
    return OcrEngine(std::make_unique<Impl>(Impl{
        std::make_unique<MultimodalOcrBackend>(config, provider),
        {OcrExecutionProvider::remote, -1, "Multimodal OCR"}, 0
    }));
}

OcrEngine::OcrEngine(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

OcrEngine::~OcrEngine() = default;

const OcrDeviceInfo &OcrEngine::active_device() const noexcept {
    return impl_->device;
}

std::size_t OcrEngine::rec_worker_count() const noexcept {
    return impl_->rec_workers;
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
    auto result = impl_->backend->recognize(image_path, timings);
    if (result.lines.empty()) {
        result.lines = reading_order(result.page);
    }
    if (result.text.empty()) {
        result.text = join_text_lines(result.page, result.lines);
    }
    return result;
}
