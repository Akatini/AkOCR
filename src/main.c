#include <windows.h>
#include <string.h>
#include <stdio.h>

#include <onnxruntime_c_api.h>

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

    const OrtApi* ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    printf("ONNX Runtime API version: %u\n", ORT_API_VERSION);
    
    char model_path[MAX_PATH];
    get_model_path(model_path, MAX_PATH, "PP-OCRv5_server_rec_infer.onnx");
    printf("model path: %s\n", model_path);

    return 0;
}