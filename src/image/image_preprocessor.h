#pragma once

#include <array>

#include "crop.h"
#include "geometry.h"

using ImageTransform = std::array<double, 9>; // 按行排列的 3×3 齐次矩阵

// 图像边缘坐标系，左上角为 (0, 0)，首像素中心为 (0.5, 0.5)。
ImagePoint transform_point(const ImageTransform &transform, ImagePoint point);

struct RectifiedText {
    RgbImage image;
    ImageTransform source_to_crop;
    ImageTransform crop_to_source;
};

class ImagePreprocessor {
public:
    RectifiedText rectify_text(const RgbImage &source, const TextQuad &quad) const;
};
