#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "crop.h"

struct OcrTextFragment;
struct OcrResult;
struct TextBaseline;

struct ImageTextStyle {
    std::wstring font_family = L"Microsoft YaHei";
    bool bold = false;
};

struct ImageTextReplacement {
    // 按 text_lines 的行和片段顺序编号，从 1 开始。
    std::size_t fragment_id;
    std::string text;
};

class ImageTextEditor {
public:
    // 单行纯色文字与背景。片段须带实际识别裁图的原图变换。
    RgbImage replace(const RgbImage &source, const OcrTextFragment &fragment,
                     std::string_view replacement, const ImageTextStyle &style = {}) const;

    // 所有片段均从 source 取样。编辑冲突或单项失败时抛出异常。
    RgbImage replace_many(const RgbImage &source, const OcrResult &recognition,
                          const std::vector<ImageTextReplacement> &replacements,
                          const ImageTextStyle &style = {}) const;

    // 先排好整段译文，再沿原基线回贴。失败时保留 output 当前内容。
    // content_left 是原图坐标中的左侧保护边界，用于保留列表图标。
    void replace_on_baselines(const RgbImage &source, RgbImage &output, const OcrResult &recognition,
                              const std::vector<TextBaseline> &baselines, std::string_view replacement,
                              const ImageTextStyle &style = {}, std::optional<int> content_left = {}) const;
};
