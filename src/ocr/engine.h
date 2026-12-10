#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>

#include "result.h"
#include "timings.h"

struct OcrModelPaths {
    std::filesystem::path detector;
    std::filesystem::path recognizer;
    std::filesystem::path dictionary;
};

struct OcrCpuOptions {
    std::size_t rec_workers = 0; // 0 按可用 CPU 数自动选择
    int rec_intra_op_threads = 0; // 0 使用 ONNX Runtime 的默认设置
};

enum class OcrExecutionProvider {
    cpu,
    directml
};

struct OcrDeviceOptions {
    OcrExecutionProvider provider = OcrExecutionProvider::cpu;
    int device_id = 0; // DirectML 使用 DXGI 适配器编号
};

class OcrEngine {
public:
    explicit OcrEngine(const OcrModelPaths &paths, const OcrCpuOptions &cpu = {},
                       const OcrDeviceOptions &device = {});
    ~OcrEngine();

    // 页面实际使用的工作线程数还会受一级框数量限制。
    std::size_t rec_worker_count() const noexcept;

    // 每次调用返回独立的一页结果。一个引擎可串行识别多张图片。
    OcrResult recognize(const std::filesystem::path &image_path);
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings &timings);

private:
    OcrResult recognize_impl(const std::filesystem::path &image_path, OcrTimings *timings);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};
