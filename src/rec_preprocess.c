#include "rec_preprocess.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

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
void load_image_as_tensor(const char *path, float *out, int W, int H) {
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
