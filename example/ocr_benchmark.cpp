#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>

#include "ocr/engine.h"

using Clock = std::chrono::steady_clock;

static double milliseconds(Clock::duration elapsed) {
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

int main() try {
    SetConsoleOutputCP(CP_UTF8);

    wchar_t exe_path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        std::fprintf(stderr, "cannot determine project directory\n");
        return 1;
    }

    const auto assets = std::filesystem::path(exe_path).parent_path().parent_path() / "assets";
    const auto models = assets / "models";

    const auto load_start = Clock::now();
    OcrEngine engine({
        models / "PP-OCRv5_server_det_infer.onnx",
        models / "PP-OCRv5_server_rec_infer.onnx",
        models / "ppocrv5_dict.txt"
    });
    std::printf("Model initialization: %.2f ms\n", milliseconds(Clock::now() - load_start));
    constexpr std::size_t runs = 3;
    std::printf("Per image: 1 warm-up, %zu timed runs; stages from the median-total run.\n", runs);
    std::fflush(stdout);

    for (const char *name : {"test1.png", "test2.png", "test3.png", "test4.png"}) {
        const auto image_path = assets / "images" / name;
        engine.recognize(image_path);

        std::array<OcrTimings, runs> samples;
        OcrResult result;
        for (auto &sample : samples) {
            result = engine.recognize(image_path, sample);
        }

        std::sort(samples.begin(), samples.end(), [](const OcrTimings &a, const OcrTimings &b) {
            return a.total < b.total;
        });
        const auto &median = samples[runs / 2];
        const auto other = median.total - median.page_detection.elapsed -
                           median.local_detection.elapsed - median.recognition.elapsed;
        const auto &rec = median.rec_detail;
        const auto rec_other = median.recognition.elapsed - rec.preprocessing -
                               rec.inference - rec.decoding;

        std::size_t fragments = 0;
        for (const auto &line : result.lines) {
            fragments += line.size();
        }

        std::printf("\n%s (%d x %d), %zu lines, %zu fragments\n",
                    name, result.page.image_width, result.page.image_height,
                    result.lines.size(), fragments);
        std::printf("Total: %.2f ms (%.2f-%.2f ms)\n", milliseconds(median.total),
                    milliseconds(samples.front().total), milliseconds(samples.back().total));
        std::printf("Page det: %.2f ms (%zu calls)\n",
                    milliseconds(median.page_detection.elapsed), median.page_detection.calls);
        std::printf("Local det: %.2f ms (%zu calls)\n",
                    milliseconds(median.local_detection.elapsed), median.local_detection.calls);
        std::printf("Rec: %.2f ms (%zu crops)\n",
                    milliseconds(median.recognition.elapsed), median.recognition.calls);
        std::printf("  Preprocess: %.2f ms\n", milliseconds(rec.preprocessing));
        std::printf("  Run: %.2f ms (%zu calls), including %.2f ms on %zu multi-window crops\n",
                    milliseconds(rec.inference), rec.inference_calls,
                    milliseconds(rec.multi_window_inference), rec.multi_window_crops);
        std::printf("  Decode: %.2f ms\n", milliseconds(rec.decoding));
        std::printf("  Rec other: %.2f ms\n", milliseconds(rec_other));
        std::printf("Other: %.2f ms\n", milliseconds(other));
        std::printf("%s\n", result.text.c_str());
        std::fflush(stdout);
    }
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "OCR benchmark error: %s\n", error.what());
    return 1;
}
