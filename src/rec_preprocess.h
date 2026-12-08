#ifndef AK_OCR_REC_PREPROCESS_H
#define AK_OCR_REC_PREPROCESS_H

/* out 至少能存放 3 * W * H 个 float，按 CHW 排列。 */
void load_image_as_tensor(const char *path, float *out, int W, int H);

#endif
