#include "det.h"

#include <stdio.h>
#ifdef AK_OCR_DET_TEST
#include <windows.h>
#include <filesystem>
#endif

// 查看检测模型信息
void det_print_model_info(const Ort::Session &session) {
    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session.GetInputNameAllocated(0, allocator);
    const auto output_name = session.GetOutputNameAllocated(0, allocator);
    const auto input_type = session.GetInputTypeInfo(0);
    const auto dims = input_type.GetTensorTypeAndShapeInfo().GetShape();

    printf("det input: %s\n", input_name.get());
    printf("det output: %s\n", output_name.get());

    if (dims.size() == 4) {
        printf("det input shape: [%lld, %lld, %lld, %lld]\n",
               static_cast<long long>(dims[0]), static_cast<long long>(dims[1]),
               static_cast<long long>(dims[2]), static_cast<long long>(dims[3]));
    } else {
        printf("det input rank: %zu\n", dims.size());
    }
}

#ifdef AK_OCR_DET_TEST
int main(int argc, char **argv) try {
    wchar_t wpath[MAX_PATH];
    std::filesystem::path model_path;
    if (argc > 1) {
        if (MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, wpath, MAX_PATH) == 0) {
            fprintf(stderr, "cannot convert model path: %s\n", argv[1]);
            return 1;
        }
        model_path = wpath;
    } else {
        const DWORD length = GetModuleFileNameW(nullptr, wpath, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) {
            fprintf(stderr, "cannot determine executable path\n");
            return 1;
        }
        model_path = std::filesystem::path(wpath).parent_path().parent_path()
            / "assets" / "models" / "PP-OCRv5_server_det_infer.onnx";
    }

    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "det");
    Ort::SessionOptions options;
    const Ort::Session session(env, model_path.c_str(), options);
    det_print_model_info(session);
    return 0;
} catch (const Ort::Exception &error) {
    fprintf(stderr, "det error: %s\n", error.what());
    return 1;
}
#endif
