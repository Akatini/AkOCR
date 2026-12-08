#include <windows.h>
#include <string.h>
#include <stdio.h>

#include <onnxruntime_cxx_api.h>

#include "rec/rec_preprocess.h"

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

// 单个文件导入
static void load_image(const char *file, float *out, int W, int H) {
    char img_path[MAX_PATH];
    snprintf(img_path, MAX_PATH, "%s\\assets\\images\\%s", g_project_dir, file);
    load_image_as_tensor(img_path, out, W, H);
    printf("image loaded: %s\n", img_path);
}

int main() try {
    SetConsoleOutputCP(CP_UTF8); // 终端输出转UTF-8

    init_project_dir();

    printf("ONNX Runtime API version: %u\n", ORT_API_VERSION);
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "test");
    Ort::SessionOptions opts;

    // 加载模型
    char model_path[MAX_PATH];
    get_model_path(model_path, MAX_PATH, "PP-OCRv5_server_rec_infer.onnx");
    wchar_t wpath[MAX_PATH]; // UTF-8 -> UTF-16(Win)
    if (MultiByteToWideChar(CP_UTF8, 0, model_path, -1, wpath, MAX_PATH) == 0) {
        fprintf(stderr, "cannot convert model path: %s\n", model_path);
        return 1;
    }
    printf("model path: %s\n", model_path);
    // 加载字典
    if (load_dict("ppocrv5_dict.txt") < 0) return 1;

    Ort::Session session(env, wpath, opts);
    printf("model loaded: %s\n", model_path);

    /* 4. 验证：查模型的输入输出个数 */
    const size_t n_in = session.GetInputCount();
    const size_t n_out = session.GetOutputCount();
    printf("inputs: %zu, outputs: %zu\n", n_in, n_out);
    if (n_in != 1 || n_out != 1) {
        fprintf(stderr, "expected one recognition input and one output\n");
        return 1;
    }

    /* 5. 造一个假输入：1×3×48×320 的 float 张量 */
    float input_data[1 * 3 * 48 * 320];
    load_image("test.png", input_data, 320, 48);

    const auto mem_info = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const int64_t input_shape[] = {1, 3, 48, 320};
    auto input_tensor = Ort::Value::CreateTensor<float>(
        mem_info, input_data, sizeof(input_data) / sizeof(input_data[0]), input_shape, 4);

    Ort::AllocatorWithDefaultOptions allocator;
    const auto input_name = session.GetInputNameAllocated(0, allocator);
    const auto output_name = session.GetOutputNameAllocated(0, allocator);
    printf("input[0]: %s\n", input_name.get());
    printf("output[0]: %s\n", output_name.get());

    const char *input_names[] = {input_name.get()};
    const char *output_names[] = {output_name.get()};
    const auto outputs = session.Run(Ort::RunOptions{nullptr}, input_names,
                                     &input_tensor, 1, output_names, 1);
    const auto output_info = outputs.front().GetTensorTypeAndShapeInfo();
    const auto dims = output_info.GetShape();
    if (dims.size() != 3) {
        fprintf(stderr, "expected a three-dimensional recognition output\n");
        return 1;
    }
    printf("output shape: [%lld, %lld, %lld]\n",
           static_cast<long long>(dims[0]), static_cast<long long>(dims[1]),
           static_cast<long long>(dims[2]));

    /* 拿输出数据指针 + CTC 解码 */
    const float *out_data = outputs.front().GetTensorData<float>();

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

    return 0;
} catch (const Ort::Exception &error) {
    fprintf(stderr, "ORT error: %s\n", error.what());
    return 1;
}
