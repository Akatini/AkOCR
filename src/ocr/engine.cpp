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

static Ort::SessionOptions make_session_options(const OcrDeviceOptions &device, int intra_op_threads) {
    if (intra_op_threads < 0) {
        throw std::invalid_argument("invalid CPU recognition thread settings");
    }
    Ort::SessionOptions options;
    if (intra_op_threads != 0) {
        options.SetIntraOpNumThreads(intra_op_threads);
    }
    if (device.provider == OcrExecutionProvider::cpu) {
        return options;
    }

#ifdef _WIN32
    if (device.device_id < 0) {
        throw std::invalid_argument("DirectML adapter index must be non-negative");
    }
    // 通过运行时 DLL 查询可选入口，CPU 版本也能加载同一个程序。
    using AppendDirectML = OrtStatus *(ORT_API_CALL *)(OrtSessionOptions *, int);
    const HMODULE runtime = GetModuleHandleW(L"onnxruntime.dll");
    const auto providers = Ort::GetAvailableProviders();
    if (!runtime || std::find(providers.begin(), providers.end(), "DmlExecutionProvider") ==
                        providers.end()) {
        throw std::runtime_error("DirectML requires a DirectML-enabled onnxruntime.dll");
    }
    const auto append = reinterpret_cast<AppendDirectML>(
        GetProcAddress(runtime, "OrtSessionOptionsAppendExecutionProvider_DML"));
    if (!append) {
        throw std::runtime_error("ONNX Runtime is missing the DirectML provider entry point");
    }
    options.DisableMemPattern();
    options.SetExecutionMode(ORT_SEQUENTIAL);
    Ort::ThrowOnError(append(options, device.device_id));
#else
    throw std::runtime_error("DirectML requires Windows");
#endif
    return options;
}

static std::size_t select_rec_workers(const OcrCpuOptions &cpu, const OcrDeviceOptions &device) {
    if (device.provider == OcrExecutionProvider::directml) {
        // DirectML 会话要求串行调用 Run。
        if (cpu.rec_workers > 1) {
            throw std::invalid_argument("DirectML requires one rec worker per session");
        }
        return 1;
    }
    return cpu.rec_workers == 0 ? std::clamp(available_logical_cpus() / 4, 1u, 4u) : cpu.rec_workers;
}

struct OcrEngine::Impl {
    Impl(const OcrModelPaths &paths, const OcrCpuOptions &cpu, const OcrDeviceOptions &device,
         std::size_t rec_workers)
        : detector(env, paths.detector.c_str(), make_session_options(device, 0)),
          recognizer(env, paths.recognizer.c_str(),
                     make_session_options(device, cpu.rec_intra_op_threads), paths.dictionary),
          pipeline(detector, recognizer, rec_workers) {}

    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr"};
    TextDetector detector;
    TextRecognizer recognizer;
    OcrPipeline pipeline;
};

OcrEngine::OcrEngine(const OcrModelPaths &paths, const OcrCpuOptions &cpu,
                     const OcrDeviceOptions &device)
    : impl_(std::make_unique<Impl>(paths, cpu, device, select_rec_workers(cpu, device))) {}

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
