#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "ocr/engine.h"

using Clock = std::chrono::steady_clock;

static double milliseconds(Clock::duration elapsed) {
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

constexpr std::size_t runs = 3;

struct BenchmarkResult {
    OcrResult ocr;
    std::array<OcrTimings, runs> samples;
};

static BenchmarkResult measure_image(OcrEngine &engine, const std::filesystem::path &image_path) {
    BenchmarkResult result;
    const auto warmup = engine.recognize(image_path);
    for (auto &sample : result.samples) {
        result.ocr = engine.recognize(image_path, sample);
        if (result.ocr.text != warmup.text) {
            throw std::runtime_error("OCR text changed between runs: " + image_path.u8string());
        }
    }
    std::sort(result.samples.begin(), result.samples.end(), [](const OcrTimings &a, const OcrTimings &b) {
        return a.total < b.total;
    });
    return result;
}

static void print_result(const char *name, const BenchmarkResult &result) {
    const auto &ocr = result.ocr;
    const auto &samples = result.samples;
    const auto &median = samples[runs / 2];
    const auto other = median.total - median.page_detection.elapsed -
                       median.local_detection.elapsed - median.recognition_wall;
    const auto &rec = median.rec_detail;
    const auto rec_other = median.recognition.elapsed - rec.preprocessing -
                           rec.inference - rec.decoding;

    std::size_t fragments = 0;
    for (const auto &line : ocr.lines) {
        fragments += line.size();
    }

    std::printf("\n%s (%d x %d), %zu lines, %zu fragments\n",
                name, ocr.page.image_width, ocr.page.image_height, ocr.lines.size(), fragments);
    std::printf("Total: %.2f ms (%.2f-%.2f ms)\n", milliseconds(median.total),
                milliseconds(samples.front().total), milliseconds(samples.back().total));
    std::printf("Page det: %.2f ms (%zu calls)\n",
                milliseconds(median.page_detection.elapsed), median.page_detection.calls);
    std::printf("Local det: %.2f ms (%zu calls)\n",
                milliseconds(median.local_detection.elapsed), median.local_detection.calls);
    std::printf("Rec phase wall time: %.2f ms\n", milliseconds(median.recognition_wall));
    std::printf("Rec accumulated: %.2f ms (%zu crops)\n",
                milliseconds(median.recognition.elapsed), median.recognition.calls);
    std::printf("  Preprocess: %.2f ms\n", milliseconds(rec.preprocessing));
    std::printf("  Run: %.2f ms (%zu calls), including %.2f ms on %zu multi-window crops\n",
                milliseconds(rec.inference), rec.inference_calls,
                milliseconds(rec.multi_window_inference), rec.multi_window_crops);
    std::printf("  Decode: %.2f ms\n", milliseconds(rec.decoding));
    std::printf("  Rec other: %.2f ms\n", milliseconds(rec_other));
    std::printf("Other: %.2f ms\n", milliseconds(other));
    std::printf("%s\n", ocr.text.c_str());
    std::fflush(stdout);
}

static void print_device(const OcrEngine &engine, const char *requested) {
    const auto &device = engine.active_device();
    std::printf("Requested device: %s\n", requested);
    if (device.provider == OcrExecutionProvider::directml) {
        std::printf("Active device: DirectML adapter %d (%s)\n", device.device_id, device.name.c_str());
    } else {
        std::printf("Active device: CPU\n");
    }
    std::printf("Rec worker limit: %zu\n", engine.rec_worker_count());
    std::fflush(stdout);
}

static void compare_gpu_backend(const OcrModelPaths &paths, const std::filesystem::path &images,
                                int device_id) {
    constexpr std::array<const char *, 2> names{"test1.png", "test3.png"};
    std::array<BenchmarkResult, names.size()> gpu_results;
    const OcrCpuOptions cpu_options{1, 0};
    {
        auto gpu = OcrEngine::local(paths, cpu_options, {OcrExecutionProvider::directml, device_id});
        print_device(gpu, "gpu");
        for (std::size_t i = 0; i < names.size(); ++i) {
            gpu_results[i] = measure_image(gpu, images / names[i]);
            print_result(names[i], gpu_results[i]);
        }
    }

    std::printf("\nCPU (one rec worker, ORT default threads)\n");
    std::fflush(stdout);
    auto cpu = OcrEngine::local(paths, cpu_options);
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto result = measure_image(cpu, images / names[i]);
        print_result(names[i], result);
        const auto &gpu = gpu_results[i];
        const auto &cpu_median = result.samples[runs / 2];
        const auto &gpu_median = gpu.samples[runs / 2];
        std::printf("GPU comparison %s: %.2fx page speed, text %s, rec Run calls %zu (CPU) / %zu (GPU)\n",
                    names[i], milliseconds(cpu_median.total) / milliseconds(gpu_median.total),
                    result.ocr.text == gpu.ocr.text ? "identical" : "differs",
                    cpu_median.rec_detail.inference_calls, gpu_median.rec_detail.inference_calls);
        std::fflush(stdout);
    }
}

int main(int argc, char **argv) try {
    SetConsoleOutputCP(CP_UTF8);

    const bool compare_cpu = argc > 1 && std::string_view(argv[1]) == "--compare-cpu";
    const bool compare_gpu = argc > 1 && std::string_view(argv[1]) == "--compare-gpu";
    const bool select_device = argc > 1 && std::string_view(argv[1]) == "auto";
    if (argc > 4 || ((compare_gpu || select_device) && argc > 3) ||
        (argc > 1 && !compare_cpu && !compare_gpu && !select_device)) {
        throw std::invalid_argument(
            "usage: ocr_benchmark [auto [cpu|gpu] | --compare-cpu [rec_intra_op_threads [rec_workers|auto]]"
            " | --compare-gpu [dxgi_adapter]]");
    }
    OcrDeviceOptions device;
    const char *requested_device = "cpu";
    if (select_device) {
        requested_device = argc == 3 ? argv[2] : "auto";
        const std::string_view value(requested_device);
        if (argc == 2) {
            device.provider = OcrExecutionProvider::automatic;
        } else if (value == "gpu") {
            device.provider = OcrExecutionProvider::directml;
        } else if (value != "cpu") {
            throw std::invalid_argument("auto accepts cpu or gpu as the device parameter");
        }
    }

    int device_id = 0;
    if (compare_gpu && argc == 3) {
        const std::string_view value(argv[2]);
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, device_id);
        if (parsed.ec != std::errc{} || parsed.ptr != end || device_id < 0) {
            throw std::invalid_argument("dxgi_adapter must be a non-negative integer");
        }
    }
    int rec_threads = 4;
    if (compare_cpu && argc >= 3) {
        const std::string_view value(argv[2]);
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, rec_threads);
        if (parsed.ec != std::errc{} || parsed.ptr != end || rec_threads < 0) {
            throw std::invalid_argument(
                "rec_intra_op_threads must be a non-negative integer (0 uses the ORT default)");
        }
    }
    std::size_t compare_workers = 2;
    if (argc == 4) {
        const std::string_view value(argv[3]);
        if (value == "auto") {
            compare_workers = 0;
        } else {
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, compare_workers);
            if (parsed.ec != std::errc{} || parsed.ptr != end || compare_workers < 2) {
                throw std::invalid_argument("rec_workers must be auto or an integer of at least 2");
            }
        }
    }

    wchar_t exe_path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        std::fprintf(stderr, "cannot determine project directory\n");
        return 1;
    }

    const auto assets = std::filesystem::path(exe_path).parent_path().parent_path() / "assets";
    const auto models = assets / "models";

    const OcrModelPaths paths{
        models / "PP-OCRv5_server_det_infer.onnx",
        models / "PP-OCRv5_server_rec_infer.onnx",
        models / "ppocrv5_dict.txt"
    };
    const auto images = assets / "images";
    std::printf("Per image: 1 warm-up, %zu timed runs; stages from the median-total run.\n", runs);

    if (compare_gpu) {
        compare_gpu_backend(paths, images, device_id);
        return 0;
    }
    if (!compare_cpu) {
        const auto load_start = Clock::now();
        auto engine = OcrEngine::local(paths, {}, device);
        std::printf("Model initialization: %.2f ms\n", milliseconds(Clock::now() - load_start));
        print_device(engine, requested_device);
        for (const auto *name : {"test1.png", "test2.png", "test3.png", "test4.png"}) {
            print_result(name, measure_image(engine, images / name));
        }
        return 0;
    }

    constexpr std::array<const char *, 2> names{"test1.png", "test3.png"};
    std::array<BenchmarkResult, names.size()> baseline;
    const std::string thread_label = rec_threads == 0 ? "default (0)" : std::to_string(rec_threads);
    const std::string comparison_label = compare_workers == 0 ? "auto" : std::to_string(compare_workers);
    std::printf("CPU comparison: 1 vs %s rec workers; ORT rec intra-op threads: %s\n",
                comparison_label.c_str(), thread_label.c_str());
    for (const auto workers : {std::size_t{1}, compare_workers}) {
        auto engine = OcrEngine::local(paths, {workers, rec_threads});
        const auto worker_limit = engine.rec_worker_count();
        std::printf("\nCPU rec worker limit: %zu%s; ORT rec intra-op threads: %s\n",
                    worker_limit, workers == 0 ? " (auto)" : "", thread_label.c_str());
        std::fflush(stdout);
        if (workers == 0 && worker_limit == 1) {
            std::printf("Auto selected the baseline worker count.\n");
            break;
        }
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto result = measure_image(engine, images / names[i]);
            print_result(names[i], result);
            if (workers == 1) {
                baseline[i] = std::move(result);
                continue;
            }
            const auto &before = baseline[i];
            const auto &serial = before.samples[runs / 2];
            const auto &parallel = result.samples[runs / 2];
            if (result.ocr.text != before.ocr.text ||
                parallel.recognition.calls != serial.recognition.calls ||
                parallel.rec_detail.inference_calls != serial.rec_detail.inference_calls) {
                throw std::runtime_error("OCR output or recognition work differs between worker counts");
            }
            std::printf("Comparison %s: %.2fx page speed, identical text and inference counts\n",
                        names[i], milliseconds(serial.total) / milliseconds(parallel.total));
            std::fflush(stdout);
        }
    }
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR benchmark error: %s\n", error.what());
    return 1;
}
