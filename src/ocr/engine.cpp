#include "engine.h"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include "det/det.h"
#include "ocr.h"
#include "reading_order.h"
#include "rec/rec.h"

#ifdef _WIN32
#include <windows.h>
#include <dxgi.h>
#include <wrl/client.h>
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

class OcrDeviceSelector {
public:
    explicit OcrDeviceSelector(OcrExecutionProvider requested) {
#ifdef _WIN32
        if (requested != OcrExecutionProvider::cpu) {
            const auto runtime = GetModuleHandleW(L"onnxruntime.dll");
            const auto providers = Ort::GetAvailableProviders();
            if (runtime && std::find(providers.begin(), providers.end(), "DmlExecutionProvider") !=
                               providers.end()) {
                append_directml_ = reinterpret_cast<AppendDirectML>(
                    GetProcAddress(runtime, "OrtSessionOptionsAppendExecutionProvider_DML"));
            }
        }
#else
        (void)requested;
#endif
    }

    bool has_directml() const noexcept {
#ifdef _WIN32
        return append_directml_ != nullptr;
#else
        return false;
#endif
    }

    std::vector<OcrDeviceInfo> gpu_candidates(int requested_id) const {
        std::vector<OcrDeviceInfo> candidates;
#ifdef _WIN32
        if (!has_directml()) {
            return candidates;
        }
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) {
            return candidates;
        }

        // DirectML 使用 DXGI 枚举的原始编号，跳过软件适配器时保留该编号。
        const int start_id = requested_id >= 0 ? requested_id : 0;
        for (int id = start_id; requested_id < 0 || id == requested_id; ++id) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(static_cast<UINT>(id), adapter.GetAddressOf()))) {
                break;
            }
            DXGI_ADAPTER_DESC1 description{};
            if (FAILED(adapter->GetDesc1(&description)) ||
                (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
                if (requested_id >= 0) {
                    break;
                }
                continue;
            }

            char name[512]{};
            const int length = WideCharToMultiByte(CP_UTF8, 0, description.Description, -1,
                                                   name, sizeof(name), nullptr, nullptr);
            candidates.push_back({OcrExecutionProvider::directml, id,
                                  length > 0 ? name : "DXGI adapter " + std::to_string(id)});
            if (requested_id >= 0) {
                break;
            }
        }
#else
        (void)requested_id;
#endif
        return candidates;
    }

    Ort::SessionOptions session_options(const OcrDeviceInfo &device, int intra_op_threads) const {
        Ort::SessionOptions options;
        if (intra_op_threads != 0) {
            options.SetIntraOpNumThreads(intra_op_threads);
        }
#ifdef _WIN32
        if (device.provider == OcrExecutionProvider::directml) {
            options.DisableMemPattern();
            options.SetExecutionMode(ORT_SEQUENTIAL);
            Ort::ThrowOnError(append_directml_(options, device.device_id));
        }
#else
        (void)device;
#endif
        return options;
    }

private:
#ifdef _WIN32
    using AppendDirectML = OrtStatus *(ORT_API_CALL *)(OrtSessionOptions *, int);
    AppendDirectML append_directml_ = nullptr;
#endif
};

static std::size_t cpu_worker_count(const OcrCpuOptions &cpu) {
    return cpu.rec_workers == 0 ? std::clamp(available_logical_cpus() / 4, 1u, 4u)
                                : cpu.rec_workers;
}

static bool is_model_error(OrtErrorCode code) {
    return code == ORT_NO_SUCHFILE || code == ORT_NO_MODEL ||
           code == ORT_INVALID_PROTOBUF || code == ORT_INVALID_GRAPH;
}

struct OcrEngine::Impl {
    Impl(const OcrModelPaths &paths, const OcrCpuOptions &cpu, const OcrDeviceSelector &selector,
         OcrDeviceInfo selected)
        : device(std::move(selected)),
          detector(env, paths.detector.c_str(), selector.session_options(device, 0)),
          recognizer(env, paths.recognizer.c_str(),
                     selector.session_options(device, cpu.rec_intra_op_threads), paths.dictionary),
          pipeline(detector, recognizer, device.provider == OcrExecutionProvider::directml
              ? 1 : cpu_worker_count(cpu)) {}

    OcrDeviceInfo device;
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr"};
    TextDetector detector;
    TextRecognizer recognizer;
    OcrPipeline pipeline;
};

OcrEngine::OcrEngine(const OcrModelPaths &paths, const OcrCpuOptions &cpu,
                     const OcrDeviceOptions &device) {
    if (cpu.rec_intra_op_threads < 0 || device.device_id < -1) {
        throw std::invalid_argument("invalid OCR thread settings or DXGI adapter index");
    }
    const bool require_gpu = device.provider == OcrExecutionProvider::directml;
    if (require_gpu && cpu.rec_workers > 1) {
        throw std::invalid_argument("DirectML requires one rec worker per session");
    }

    const OcrDeviceSelector selector(device.provider);
    if (device.provider != OcrExecutionProvider::cpu) {
        if (require_gpu && !selector.has_directml()) {
            throw std::runtime_error("DirectML requires a DirectML-enabled onnxruntime.dll on Windows");
        }

        std::exception_ptr gpu_error;
        for (auto &candidate : selector.gpu_candidates(device.device_id)) {
            try {
                impl_ = std::make_unique<Impl>(paths, cpu, selector, std::move(candidate));
                return;
            } catch (const Ort::Exception &error) {
                if (is_model_error(error.GetOrtErrorCode())) {
                    throw;
                }
                gpu_error = std::current_exception();
            }
        }
        if (require_gpu) {
            if (gpu_error) {
                std::rethrow_exception(gpu_error);
            }
            throw std::runtime_error("no matching DirectML hardware adapter found");
        }
    }

    impl_ = std::make_unique<Impl>(paths, cpu, selector, OcrDeviceInfo{OcrExecutionProvider::cpu, -1, "CPU"});
}

OcrEngine::~OcrEngine() = default;

const OcrDeviceInfo &OcrEngine::active_device() const noexcept {
    return impl_->device;
}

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
