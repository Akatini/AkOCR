#include "ocr.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <utility>

#include "det/det.h"
#include "image/crop.h"
#include "rec/rec.h"
#include "stb/stb_image.h"

template <typename Function>
static auto measure_stage(OcrStageTiming *timing, Function run) {
    if (!timing) {
        return run();
    }

    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto result = run();
    timing->elapsed += Clock::now() - start;
    ++timing->calls;
    return result;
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

static TextBox to_image_box(TextBox box, const TextBox &parent) {
    box.left += parent.left;
    box.right += parent.left;
    box.top += parent.top;
    box.bottom += parent.top;
    return box;
}

OcrPipeline::OcrPipeline(TextDetector &detector, TextRecognizer &recognizer)
    : detector_(detector), recognizer_(recognizer) {}

OcrPage OcrPipeline::recognize_image(const std::filesystem::path &image_path, OcrTimings *timings) {
    constexpr float min_rec_score = 0.80f;
    constexpr int local_crop_margin = 4;

#ifdef _WIN32
    std::unique_ptr<std::FILE, decltype(&std::fclose)> source(
        _wfopen(image_path.c_str(), L"rb"), std::fclose);
#else
    std::unique_ptr<std::FILE, decltype(&std::fclose)> source(
        std::fopen(image_path.c_str(), "rb"), std::fclose);
#endif
    if (!source) {
        throw std::runtime_error("cannot open image: " + image_path.u8string());
    }

    OcrPage page;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(
        stbi_load_from_file(source.get(), &page.image_width, &page.image_height, nullptr, 3),
        stbi_image_free);
    source.reset();
    if (!image) {
        throw std::runtime_error("cannot decode image: " + image_path.u8string());
    }
    const auto boxes = measure_stage(timings ? &timings->page_detection : nullptr, [&] {
        return detector_.detect(image.get(), page.image_width, page.image_height);
    });

    const auto recognize_crop = [&](const RgbImage &crop, const TextBox &detection,
                                    const OcrRect &crop_rect, bool from_local_detection) {
        auto result = measure_stage(timings ? &timings->recognition : nullptr, [&] {
            return recognizer_.recognize_with_score(crop.pixels.data(), crop.width, crop.height);
        });
        const bool accepted = !result.text.empty() && result.score >= min_rec_score;
        return OcrRecognition{
            detection, crop_rect, std::move(result.text), result.score, accepted,
            from_local_detection
        };
    };

    page.regions.reserve(boxes.size());
    for (const auto &box : boxes) {
        OcrRegion region{box, {}, {}};
        const auto crop = crop_rgb(image.get(), page.image_width, page.image_height,
                                   box.left, box.top, box.right, box.bottom);
        const auto local_boxes = measure_stage(timings ? &timings->local_detection : nullptr, [&] {
            return detector_.detect_local(crop.pixels.data(), crop.width, crop.height);
        });

        for (const auto &local_box : local_boxes) {
            region.local_detections.push_back(to_image_box(local_box, box));
        }

        bool recognized_local_text = false;
        const auto groups = group_local_boxes(local_boxes);
        for (const auto &local_box : groups) {
            const int left = std::max(0, local_box.left - local_crop_margin);
            const int top = std::max(0, local_box.top - local_crop_margin);
            const int right = std::min(crop.width, local_box.right + local_crop_margin);
            const int bottom = std::min(crop.height, local_box.bottom + local_crop_margin);
            const auto local_crop = crop_rgb(crop.pixels.data(), crop.width, crop.height,
                                              left, top, right, bottom);
            const OcrRect crop_rect{box.left + left, box.top + top,
                                    box.left + right, box.top + bottom};
            auto recognition = recognize_crop(
                local_crop, to_image_box(local_box, box), crop_rect, true);
            recognized_local_text = recognized_local_text || recognition.accepted;
            region.recognitions.push_back(std::move(recognition));
        }

        if (!recognized_local_text) {
            const OcrRect crop_rect{box.left, box.top, box.right, box.bottom};
            region.recognitions.push_back(recognize_crop(crop, box, crop_rect, false));
        }

        page.regions.push_back(std::move(region));
    }

    return page;
}
