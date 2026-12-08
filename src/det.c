#include "det.h"
#include <windows.h>
#include <stdio.h>

// 查看检测模型信息
OrtStatus *det_print_model_info(const OrtApi *ort, OrtSession *session) {
    OrtAllocator *allocator = NULL;
    OrtStatus *status = ort->GetAllocatorWithDefaultOptions(&allocator);
    if (status) return status;

    char *input_name = NULL;
    char *output_name = NULL;
    OrtTypeInfo *type_info = NULL;
    const OrtTensorTypeAndShapeInfo *shape = NULL;
    size_t rank = 0;
    int64_t dims[4];

    status = ort->SessionGetInputName(session, 0, allocator, &input_name);
    if (status) goto cleanup;

    status = ort->SessionGetOutputName(session, 0, allocator, &output_name);
    if (status) goto cleanup;

    status = ort->SessionGetInputTypeInfo(session, 0, &type_info);
    if (status) goto cleanup;

    status = ort->CastTypeInfoToTensorInfo(type_info, &shape);
    if (status) goto cleanup;

    status = ort->GetDimensionsCount(shape, &rank);
    if (status) goto cleanup;

    printf("det input: %s\n", input_name);
    printf("det output: %s\n", output_name);

    if (rank == 4) {
        status = ort->GetDimensions(shape, dims, 4);
        if (status) goto cleanup;

        printf("det input shape: [%lld, %lld, %lld, %lld]\n",
               (long long)dims[0], (long long)dims[1],
               (long long)dims[2], (long long)dims[3]);
    } else {
        printf("det input rank: %zu\n", rank);
    }

cleanup:
    if (type_info) ort->ReleaseTypeInfo(type_info);
    if (output_name) allocator->Free(allocator, output_name);
    if (input_name) allocator->Free(allocator, input_name);
    return status;
}


#if 1
int main(int argc, char **argv) {
    OrtEnv *env = NULL;
    OrtSession *session = NULL;
    OrtSessionOptions *options = NULL;
    const OrtApi *ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    const char *model_path = (argc > 1) ? argv[1] : "D:\\Projects\\CProgram\\win_c_ocr\\assets\\models\\PP-OCRv5_server_det_infer.onnx";
    OrtStatus *status = NULL;

    status = ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "det", &env);
    if (status) goto cleanup;

    status = ort->CreateSessionOptions(&options);
    if (status) goto cleanup;

    wchar_t wpath[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, model_path, -1, wpath, MAX_PATH);
    status = ort->CreateSession(env, wpath, options, &session);
    if (status) goto cleanup;

    status = det_print_model_info(ort, session);
    if (status) goto cleanup;

cleanup:
    if (status) {
        printf("det error: %s\n", ort->GetErrorMessage(status));
        ort->ReleaseStatus(status);
    }
    if (session) ort->ReleaseSession(session);
    if (options) ort->ReleaseSessionOptions(options);
    if (env) ort->ReleaseEnv(env);
    return status ? 1 : 0;
}
#endif
