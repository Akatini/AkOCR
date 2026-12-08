#include <windows.h>
#include <cstdio>
#include <exception>
#include <string.h>
#include <stdio.h>
#include <filesystem>

#include <onnxruntime_cxx_api.h>

#include "rec/rec.h"

/* ---------- 路径工具 ---------- */
static char g_project_dir[MAX_PATH];
static char g_dict[20000][5];   // 每个字符最多 4 字节（UTF-8 汉字）+ \0
static int g_dict_size = 0;

static bool init_project_dir() {
    const DWORD length = GetModuleFileNameA(nullptr, g_project_dir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return false;
    }

    char *separator = strrchr(g_project_dir, '\\');
    if (!separator) {
        return false;
    }
    *separator = '\0';  // 去掉 exe 文件名

    separator = strrchr(g_project_dir, '\\');
    if (!separator) {
        return false;
    }
    *separator = '\0';  // 去掉 bin

    return true;
}

static void get_model_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\models\\%s", g_project_dir, file);
}

static void get_dict_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\models\\%s", g_project_dir, file);
}

static void get_image_path(char *buf, size_t len, const char *file) {
    snprintf(buf, len, "%s\\assets\\images\\%s", g_project_dir, file);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);

    if (!init_project_dir()) {
        fprintf(stderr, "cannot determine project directory\n");
        return 1;
    }

    char model_path[MAX_PATH];
    char dict_path[MAX_PATH];
    char image_path[MAX_PATH];

    get_model_path(model_path, sizeof(model_path), "PP-OCRv5_server_rec_infer.onnx");
    get_dict_path(dict_path, sizeof(dict_path), "ppocrv5_dict.txt");
    get_image_path(image_path, sizeof(image_path), "test.png");

    wchar_t model_wpath[MAX_PATH];
    if (MultiByteToWideChar(CP_ACP, 0, model_path, -1, model_wpath, MAX_PATH) == 0) {
        fprintf(stderr, "cannot convert model path: %s\n", model_path);
        return 1;
    }

    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "ak_ocr");
    Ort::SessionOptions options;
    TextRecognizer recognizer(env, model_wpath, options, dict_path);

    const std::string text = recognizer.recognize(image_path);
    printf("OCR result: %s\n", text.c_str());
    return 0;
}
