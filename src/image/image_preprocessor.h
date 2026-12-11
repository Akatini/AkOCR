#pragma once

#include "crop.h"
#include "geometry.h"

// 图像边缘坐标系，左上角为 (0, 0)，首像素中心为 (0.5, 0.5)。
ImagePoint transform_point(const ImageTransform &transform, ImagePoint point);
ImageTransform invert_image_transform(const ImageTransform &transform);

struct RectifiedText {
    RgbImage image;
    ImageTransform source_to_crop;
    ImageTransform crop_to_source;
};

class ImagePreprocessor {
public:
    RectifiedText rectify_text(const RgbImage &source, const TextQuad &quad) const;
    RectifiedText rectify_text(const unsigned char *rgb, int source_width, int source_height,
                               const TextQuad &quad) const;
};
