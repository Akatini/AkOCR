#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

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
    directml,
    automatic,
    remote
};

struct OcrDeviceOptions {
    OcrExecutionProvider provider = OcrExecutionProvider::cpu;
    int device_id = -1; // -1 自动选显卡，其他非负值为 DXGI 适配器编号
};

struct OcrDeviceInfo {
    OcrExecutionProvider provider;
    int device_id; // CPU 和远程服务为 -1
    std::string name; // UTF-8
};

struct TencentOcrConfig;
struct TencentOcrProviderConfig;
struct MultimodalOcrConfig;
struct ModelApiProviderConfig;
using MultimodalOcrProviderConfig = ModelApiProviderConfig;

class OcrEngine {
public:
    static OcrEngine local(const OcrModelPaths &paths, const OcrCpuOptions &cpu = {},
                           const OcrDeviceOptions &device = {});
    static OcrEngine tencent_cloud(const TencentOcrConfig &config,
                                   const TencentOcrProviderConfig &provider);
    static OcrEngine multimodal(const MultimodalOcrConfig &config,
                                const MultimodalOcrProviderConfig &provider);
    static OcrEngine multimodal_with_detector(const MultimodalOcrConfig &config,
                                              const MultimodalOcrProviderConfig &provider,
                                              const std::filesystem::path &detector_model);
    ~OcrEngine();

    const OcrDeviceInfo &active_device() const noexcept;

    // 本地工作线程上限。远程服务返回 0。
    std::size_t rec_worker_count() const noexcept;

    // 每次调用返回独立的一页结果。一个引擎可串行识别多张图片。
    OcrResult recognize(const std::filesystem::path &image_path);
    OcrResult recognize(const std::filesystem::path &image_path, OcrTimings &timings);

private:
    struct Impl;
    explicit OcrEngine(std::unique_ptr<Impl> impl) noexcept;
    OcrResult recognize_impl(const std::filesystem::path &image_path, OcrTimings *timings);

    std::unique_ptr<Impl> impl_;
};
