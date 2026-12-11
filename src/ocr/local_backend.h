#pragma once

#include "backend.h"
#include "engine.h"

struct LocalOcrBackendSetup {
    std::unique_ptr<OcrBackend> backend;
    OcrDeviceInfo device;
    std::size_t rec_workers;
};

LocalOcrBackendSetup create_local_ocr_backend(const OcrModelPaths &paths, const OcrCpuOptions &cpu,
                                             const OcrDeviceOptions &device);
