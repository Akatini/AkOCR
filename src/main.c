#include <windows.h>
#include <string.h>
#include <stdio.h>

#include <onnxruntime_c_api.h>



#define CHECK_ORT(call) do { \
    OrtStatus* st_ = (call); \
    if (st_) { \
        const char* msg = ort->GetErrorMessage(st_); \
        printf("ORT error at %s: %s\n", #call, msg); \
        ort->ReleaseStatus(st_); \
        return 1; \
    } \
} while (0)

/* ---------- 路径工具 ---------- */
static char g_project_dir[MAX_PATH];

static void init_project_dir(void) {
    GetModuleFileNameA(NULL, g_project_dir, MAX_PATH);
    *strrchr(g_project_dir, '\\') = '\0';   // 去掉 exe 名 → bin
    *strrchr(g_project_dir, '\\') = '\0';   // 去掉 bin → 项目根
}

static void get_model_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\models\\%s", g_project_dir, file);
}



int main(void) {
    init_project_dir();

    // ORT版本
    const OrtApi* ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    printf("ONNX Runtime API version: %u\n", ORT_API_VERSION);
    /* 1. 创建环境 */
    OrtEnv* env = NULL;
    CHECK_ORT(ort->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "test", &env));
    /* 2. 会话选项：先用默认 */
    OrtSessionOptions* opts = NULL;
    CHECK_ORT(ort->CreateSessionOptions(&opts));
    /* 3. 加载模型 */
    char model_path[MAX_PATH];
    get_model_path(model_path, MAX_PATH, "PP-OCRv5_server_rec_infer.onnx");
    wchar_t wpath[MAX_PATH]; // UTF-8 -> UTF-16(Win)
    MultiByteToWideChar(CP_UTF8, 0, model_path, -1, wpath, MAX_PATH);
    printf("model path: %s\n", model_path);

    OrtSession* session = NULL;
    CHECK_ORT(ort->CreateSession(env, wpath, opts, &session));
    printf("model loaded: %s\n", model_path);

    /* 4. 验证：查模型的输入输出个数 */
    size_t n_in = 0, n_out = 0;
    CHECK_ORT(ort->SessionGetInputCount(session, &n_in));
    CHECK_ORT(ort->SessionGetOutputCount(session, &n_out));
    printf("inputs: %zu, outputs: %zu\n", n_in, n_out);

    /* 5. 造一个假输入：1×3×48×320 的 float 张量 */
    float input_data[1 * 3 * 48 * 320] = {0};

    /* 6. 把裸数组包成 OrtValue（引擎认识的张量对象） */
    OrtMemoryInfo* mem_info = NULL;
    CHECK_ORT(ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &mem_info));

    int64_t input_shape[4] = {1, 3, 48, 320};
    OrtValue* input_tensor = NULL;
    CHECK_ORT(ort->CreateTensorWithDataAsOrtValue(
        mem_info, input_data, sizeof(input_data),
        input_shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &input_tensor)
    );

    /* PS: 查真实的输入输出名字 */
    OrtAllocator* allocator = NULL;
    CHECK_ORT(ort->CreateAllocator(session, mem_info, &allocator));

    for (size_t i = 0; i < n_in; i++) {
        char* name = NULL;
        CHECK_ORT(ort->SessionGetInputName(session, i, allocator, &name));
        printf("input[%zu]: %s\n", i, name);
        CHECK_ORT(ort->AllocatorFree(allocator, name));
    }
    for (size_t i = 0; i < n_out; i++) {
        char* name = NULL;
        CHECK_ORT(ort->SessionGetOutputName(session, i, allocator, &name));
        printf("output[%zu]: %s\n", i, name);
        CHECK_ORT(ort->AllocatorFree(allocator, name));
    }

    /* 7. 跑推理 */
    const char* input_names[]  = {"x"};
    const char* output_names[] = {"fetch_name_0"};
    OrtValue* output_tensor = NULL;
    CHECK_ORT(ort->Run(session, NULL, input_names, (const OrtValue* const*)&input_tensor,
                    1, output_names, 1, &output_tensor));

    /* 8. 看输出的形状 */
    OrtTensorTypeAndShapeInfo* out_info = NULL;
    CHECK_ORT(ort->GetTensorTypeAndShape(output_tensor, &out_info));
    size_t out_dims = 0;
    CHECK_ORT(ort->GetDimensionsCount(out_info, &out_dims));
    int64_t dims[4] = {0};
    CHECK_ORT(ort->GetDimensions(out_info, dims, out_dims));
    printf("output shape: [%lld, %lld, %lld]\n", dims[0], dims[1], dims[2]);

    /* 收尾 */
    ort->ReleaseSession(session);
    ort->ReleaseSessionOptions(opts);
    ort->ReleaseEnv(env);



    return 0;
}