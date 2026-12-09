#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <exception>
#include <string.h>
#include <stdio.h>
#include <filesystem>
#include <memory>
#include <vector>

#include <onnxruntime_cxx_api.h>

#include "rec/rec.h"
#include "det/det.h"
#include "image/crop.h"
#include "stb/stb_image.h"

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

/* Ort::Session 在 Windows 下要求宽字符模型路径 */
static bool to_wide_path(const char *path, wchar_t *out, int out_len) {
    return MultiByteToWideChar(CP_ACP, 0, path, -1, out, out_len) != 0;
}

static std::vector<TextBox> group_local_boxes(const std::vector<TextBox> &boxes) {
    struct TextRow {
        TextBox anchor;
        std::vector<TextBox> boxes;
    };

    std::vector<TextRow> rows;
    for (const auto &box : boxes) {
        const int height = box.bottom - box.top;
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const TextRow &candidate) {
            const auto &anchor = candidate.anchor;
            const int overlap = std::min(anchor.bottom, box.bottom) - std::max(anchor.top, box.top);
            const int shorter_height = std::min(height, anchor.bottom - anchor.top);
            return overlap >= (shorter_height + 1) / 2;
        });
        if (row == rows.end()) {
            rows.push_back({box, {box}});
            continue;
        }

        row->boxes.push_back(box);
        if (height > row->anchor.bottom - row->anchor.top) {
            row->anchor = box;
        }
    }

    std::vector<TextBox> groups;
    for (auto &row : rows) {
        std::stable_sort(row.boxes.begin(), row.boxes.end(), [](const TextBox &a, const TextBox &b) {
            return a.left < b.left;
        });

        std::vector<int> heights;
        for (const auto &box : row.boxes) {
            heights.push_back(box.bottom - box.top);
        }
        std::sort(heights.begin(), heights.end());
        const int typical_height = heights[heights.size() / 2];

        TextBox group = row.boxes.front();
        for (std::size_t i = 1; i < row.boxes.size(); ++i) {
            const auto &box = row.boxes[i];
            const int gap = box.left - group.right;
            if (gap > typical_height) {
                groups.push_back(group);
                group = box;
                continue;
            }

            group.top = std::min(group.top, box.top);
            group.right = std::max(group.right, box.right);
            group.bottom = std::max(group.bottom, box.bottom);
            // 合并后的输出保留组内最低 det 分数。
            group.score = std::min(group.score, box.score);
        }
        groups.push_back(group);
    }

    return groups;
}

int main() {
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
    const auto boxes = detector.detect(image_path);
    printf("det boxes: %zu\n", boxes.size());

    int image_width = 0;
    int image_height = 0;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(
        stbi_load(image_path, &image_width, &image_height, nullptr, 3),
        stbi_image_free);

    if (!image) {
        fprintf(stderr, "cannot load image for cropping: %s\n", image_path);
        return 1;
    }

    constexpr float min_rec_score = 0.80f; // rec置信度阈值
    constexpr int local_crop_margin = 4; // 为局部框边缘的笔画留出少量像素
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto &box = boxes[i];
        const auto crop = crop_rgb(image.get(), image_width, image_height,
                                box.left, box.top, box.right, box.bottom);
        const auto local_boxes = detector.detect_local(
            crop.pixels.data(), crop.width, crop.height);

        bool recognized_local_text = false;
        if (!local_boxes.empty()) {
            const auto groups = group_local_boxes(local_boxes);
            for (std::size_t j = 0; j < groups.size(); ++j) {
                const auto &local_box = groups[j];
                const int left = std::max(0, local_box.left - local_crop_margin);
                const int top = std::max(0, local_box.top - local_crop_margin);
                const int bottom = std::min(crop.height, local_box.bottom + local_crop_margin);
                const int right = std::min(crop.width, local_box.right + local_crop_margin);
                const auto local_crop = crop_rgb(crop.pixels.data(), crop.width, crop.height,
                                                  left, top, right, bottom);
                const auto result = recognizer.recognize_with_score(
                    local_crop.pixels.data(), local_crop.width, local_crop.height);
                if (result.text.empty() || result.score < min_rec_score) {
                    continue;
                }

                printf("box %zu.%zu [%d, %d) x [%d, %d), det=%.3f rec=%.3f text=%s\n",
                       i, j, box.left + left, box.left + right, box.top + top, box.top + bottom,
                       local_box.score, result.score, result.text.c_str());
                recognized_local_text = true;
            }
        }

        if (recognized_local_text) {
            continue;
        }

        const auto result = recognizer.recognize_with_score(
            crop.pixels.data(), crop.width, crop.height);

        if (result.text.empty() || result.score < min_rec_score) {
            continue;
        }

        printf("box %zu det=%.3f rec=%.3f text=%s\n",
               i, box.score, result.score, result.text.c_str());
    }
    return 0;
}
