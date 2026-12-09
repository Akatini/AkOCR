#include <windows.h>
#include <cstdio>
#include <exception>
#include <string.h>

#include <onnxruntime_cxx_api.h>

#include "rec/rec.h"
#include "det/det.h"
#include "ocr/ocr.h"

/* ---------- 路径工具 ---------- */
static char g_project_dir[MAX_PATH];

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

/* Ort::Session 在 Windows 下要求宽字符模型路径 */
static bool to_wide_path(const char *path, wchar_t *out, int out_len) {
    return MultiByteToWideChar(CP_ACP, 0, path, -1, out, out_len) != 0;
}

int main() try {
    SetConsoleOutputCP(CP_UTF8);

    if (!init_project_dir()) {
        fprintf(stderr, "cannot determine project directory\n");
        return 1;
    }

    char rec_model_path[MAX_PATH];
    char dict_path[MAX_PATH];
    char image_path[MAX_PATH];
    char det_model_path[MAX_PATH];

    get_model_path(rec_model_path, sizeof(rec_model_path), "PP-OCRv5_server_rec_infer.onnx");
    get_dict_path(dict_path, sizeof(dict_path), "ppocrv5_dict.txt");
    get_image_path(image_path, sizeof(image_path), "test.png");
    get_model_path(det_model_path, sizeof(det_model_path), "PP-OCRv5_server_det_infer.onnx");

    wchar_t rec_model_wpath[MAX_PATH];
    if (!to_wide_path(rec_model_path, rec_model_wpath, MAX_PATH)) {
        fprintf(stderr, "cannot convert model path: %s\n", rec_model_path);
        return 1;
    }

    wchar_t det_model_wpath[MAX_PATH];
    if (!to_wide_path(det_model_path, det_model_wpath, MAX_PATH)) {
        fprintf(stderr, "cannot convert model path: %s\n", det_model_path);
        return 1;
    }

    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "ak_ocr");
    Ort::SessionOptions options;
    TextRecognizer recognizer(env, rec_model_wpath, options, dict_path);

    TextDetector detector(env, det_model_wpath, options);
    OcrPipeline pipeline(detector, recognizer);
    const auto page = pipeline.recognize_image(image_path);
    printf("det boxes: %zu\n", page.regions.size());

    for (std::size_t i = 0; i < page.regions.size(); ++i) {
        const auto &region = page.regions[i];
        for (std::size_t j = 0; j < region.recognitions.size(); ++j) {
            const auto &result = region.recognitions[j];
            if (!result.accepted) {
                continue;
            }

            if (result.from_local_detection) {
                const auto &crop = result.crop;
                printf("box %zu.%zu [%d, %d) x [%d, %d), det=%.3f rec=%.3f text=%s\n",
                       i, j, crop.left, crop.right, crop.top, crop.bottom,
                       result.detection.score, result.rec_score, result.text.c_str());
            } else {
                printf("box %zu det=%.3f rec=%.3f text=%s\n",
                       i, result.detection.score, result.rec_score, result.text.c_str());
            }
        }
    }

    return 0;
} catch (const std::exception &error) {
    fprintf(stderr, "OCR error: %s\n", error.what());
    return 1;
}
