#include <windows.h>
#include <string.h>
#include <stdio.h>

#include <onnxruntime_c_api.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb\stb_image.h"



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
static char g_dict[20000][5];   // 每个字符最多 4 字节（UTF-8 汉字）+ \0
static int g_dict_size = 0;

static void init_project_dir(void) {
    GetModuleFileNameA(NULL, g_project_dir, MAX_PATH);
    *strrchr(g_project_dir, '\\') = '\0';   // 去掉 exe 名 → bin
    *strrchr(g_project_dir, '\\') = '\0';   // 去掉 bin → 项目根
}

static void get_model_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\models\\%s", g_project_dir, file);
}

static void get_dict_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\models\\%s", g_project_dir, file);
}

static int load_dict(const char* file) {
    char dict_path[MAX_PATH];
    snprintf(dict_path, MAX_PATH, "%s\\assets\\models\\%s", g_project_dir, file);
    FILE *fp = fopen(dict_path, "rb");
    if (!fp) { printf("dict not found\n"); return -1; }

    char line[64];
    while (fgets(line, sizeof(line), fp) && g_dict_size < 20000) {
        size_t len = strlen(line);
        if (len > 0 && line[len-1] == '\n') line[len-1] = '\0';   // 去掉换行
        if (len > 0 && line[len-1] == '\r') line[len-1] = '\0';   // 兼容 Windows 换行
        snprintf(g_dict[g_dict_size++], 5, "%s", line);
    }
    fclose(fp);
    printf("dict size: %d\n", g_dict_size);
    return g_dict_size;
}


static int rgb_luma(const unsigned char *pixel) {
    return (77 * pixel[0] + 150 * pixel[1] + 29 * pixel[2]) / 256;
}

/* 判断边框是否偏暗（黑底白字），是则返回 1 */
static int has_dark_border(const unsigned char *img, int w, int h) {
    unsigned long long sum = 0;
    size_t stride = (size_t)w * 3;

    for (int x = 0; x < w; x++) {
        size_t col = (size_t)x * 3;
        sum += rgb_luma(img + col);
        sum += rgb_luma(img + (size_t)(h - 1) * stride + col);
    }

    for (int y = 0; y < h; y++) {
        const unsigned char *row = img + (size_t)y * stride;
        sum += rgb_luma(row);
        sum += rgb_luma(row + stride - 3);
    }

    return sum < 128ULL * (2ULL * w + 2ULL * h);
}

/* 读图 + 按比例缩放补边 + 归一化，HWC 转 CHW 排进 out */
static void load_image_as_tensor(const char *path, float *out, int W, int H) {
    int iw, ih, ch;
    unsigned char *img = stbi_load(path, &iw, &ih, &ch, 3);
    if (!img) {
        printf("load image failed: %s\n", path);
        exit(1);
    }
    int invert = has_dark_border(img, iw, ih);

    double scale_w = (double)W / iw;
    double scale_h = (double)H / ih;
    double scale = scale_w < scale_h ? scale_w : scale_h;

    int resized_w = (int)(iw * scale + 0.5);
    int resized_h = (int)(ih * scale + 0.5);
    if (resized_w < 1) resized_w = 1;
    if (resized_h < 1) resized_h = 1;

    int top = (H - resized_h) / 2;
    size_t plane_size = (size_t)H * W;

    for (size_t i = 0; i < 3 * plane_size; i++) {
        out[i] = 0.0f;
    }
    // 上下居中填充、左对齐，剩余填 0（黑），与训练一致
    for (int y = 0; y < resized_h; y++) {
        int sy = (int)((size_t)y * ih / resized_h);
        for (int x = 0; x < resized_w; x++) {
            int sx = (int)((size_t)x * iw / resized_w);
            size_t src = ((size_t)sy * iw + sx) * 3;
            size_t dst = (size_t)(top + y) * W + x;

            for (int c = 0; c < 3; c++) {
                int pixel = img[src + c];
                if (invert) {
                    pixel = 255 - pixel;
                }
                float v = pixel / 255.0f;
                out[c * plane_size + dst] = (v - 0.5f) / 0.5f;
            }
        }
    }

    stbi_image_free(img);
}

// 单个文件导入
static void load_image(const char *file, float *out, int W, int H) {
    char img_path[MAX_PATH];
    snprintf(img_path, MAX_PATH, "%s\\assets\\images\\%s", g_project_dir, file);
    load_image_as_tensor(img_path, out, W, H);
    printf("image loaded: %s\n", img_path);
}

int main(void) {
    SetConsoleOutputCP(CP_UTF8); // 终端输出转UTF-8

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
    /* 3. 加载 */
    // 加载模型
    char model_path[MAX_PATH];
    get_model_path(model_path, MAX_PATH, "PP-OCRv5_server_rec_infer.onnx");
    wchar_t wpath[MAX_PATH]; // UTF-8 -> UTF-16(Win)
    MultiByteToWideChar(CP_UTF8, 0, model_path, -1, wpath, MAX_PATH);
    printf("model path: %s\n", model_path);
    // 加载字典
    if (load_dict("ppocrv5_dict.txt") < 0) return 1;

    OrtSession* session = NULL;
    CHECK_ORT(ort->CreateSession(env, wpath, opts, &session));
    printf("model loaded: %s\n", model_path);

    /* 4. 验证：查模型的输入输出个数 */
    size_t n_in = 0, n_out = 0;
    CHECK_ORT(ort->SessionGetInputCount(session, &n_in));
    CHECK_ORT(ort->SessionGetOutputCount(session, &n_out));
    printf("inputs: %zu, outputs: %zu\n", n_in, n_out);

    /* 5. 造一个假输入：1×3×48×320 的 float 张量 */
    float input_data[1 * 3 * 48 * 320];
    load_image("test.png", input_data, 320, 48);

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


    /* 拿输出数据指针 + CTC 解码 */
    float *out_data = NULL;
    CHECK_ORT(ort->GetTensorMutableData(output_tensor, (void**)&out_data));

    int T = (int)dims[1]; int C = (int)dims[2];         // 时间步、类别数（用实际打印的值）
    int last = 0;                   // 上一步的编号，用于去重
    printf("OCR result: ");
    for (int t = 0; t < T; t++) {
        int best = 0;
        float best_p = out_data[t * C + 0];
        for (int c = 1; c < C; c++) {           // argmax：找概率最大的字符
            if (out_data[t * C + c] > best_p) {
                best_p = out_data[t * C + c];
                best = c;
            }
        }
        if (best != 0 && best != last)          // 跳过空白符(0)和相邻重复
            printf("%s", g_dict[best - 1]);       // 编号 i 对应字典第 i-1 行
        last = best;
    }
    printf("\n");

    /* 收尾 */
    ort->ReleaseSession(session);
    ort->ReleaseSessionOptions(opts);
    ort->ReleaseEnv(env);

    return 0;
}