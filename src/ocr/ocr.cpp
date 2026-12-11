#include "ocr.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "det/det.h"
#include "image/crop.h"
#include "image/image_preprocessor.h"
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
            group.polygon.reset(); // 合并框只保留矩形，原四点分别保存在 local_detections。
        }
        groups.push_back(group);
    }

    return groups;
}

static TextQuad map_to_source(TextQuad quad, const ImageTransform &transform, const OcrPage &page) {
    for (auto &point : quad) {
        point = transform_point(transform, point);
        point.x = std::clamp(point.x, 0.0, static_cast<double>(page.image_width));
        point.y = std::clamp(point.y, 0.0, static_cast<double>(page.image_height));
    }
    return quad;
}

static TextBox to_image_box(const TextBox &box, const ImageTransform &transform, const OcrPage &page) {
    const auto quad = box.polygon.value_or(rectangle_quad(box.left, box.top, box.right, box.bottom));
    return TextBox::from_quad(map_to_source(quad, transform, page), box.score);
}

static OcrCropGeometry make_crop_geometry(const TextQuad &quad, const RgbImage &crop,
                                         const ImageTransform &crop_to_source) {
    const auto bounds = TextBox::from_quad(quad, 0);
    return {{bounds.left, bounds.top, bounds.right, bounds.bottom}, quad, crop.width, crop.height, crop_to_source};
}

static ImageTransform child_to_source(ImageTransform parent_to_source, int left, int top) {
    // 局部裁图先平移到拉正后的父图，再映射回原图。
    for (std::size_t i = 0; i < parent_to_source.size(); i += 3) {
        parent_to_source[i + 2] += parent_to_source[i] * left + parent_to_source[i + 1] * top;
    }
    return parent_to_source;
}

static bool range_has_strokes(const RgbImage &crop, int left, int right) {
    constexpr int min_contrast = 32;
    const int min_columns = std::max(2, crop.height / 5);
    const auto stride = static_cast<std::size_t>(crop.width) * 3;
    int active_columns = 0;

    for (int x = left; x < right; ++x) {
        const auto column = static_cast<std::size_t>(x) * 3;
        for (int y = 1; y < crop.height; ++y) {
            const auto offset = static_cast<std::size_t>(y) * stride + column;
            const auto *pixel = crop.pixels.data() + offset;
            const auto *above = pixel - stride;
            const int contrast = std::max({
                std::abs(pixel[0] - above[0]),
                std::abs(pixel[1] - above[1]),
                std::abs(pixel[2] - above[2])
            });
            if (contrast >= min_contrast) {
                ++active_columns;
                break;
            }
        }
        if (active_columns >= min_columns) {
            return true;
        }
    }
    return false;
}

static bool has_uncovered_strokes(const RgbImage &crop,
                                  std::vector<std::pair<int, int>> &covered_spans) {
    std::sort(covered_spans.begin(), covered_spans.end());
    int covered_right = 0;
    for (const auto &[left, right] : covered_spans) {
        if (range_has_strokes(crop, covered_right, left)) {
            return true;
        }
        covered_right = std::max(covered_right, right);
    }
    return range_has_strokes(crop, covered_right, crop.width);
}

static std::size_t non_space_characters(std::string_view text) {
    std::size_t count = 0;
    while (!text.empty()) {
        if (text.substr(0, 3) == "\xe3\x80\x80") { // 全角空格
            text.remove_prefix(3);
            continue;
        }
        const auto byte = static_cast<unsigned char>(text.front());
        const bool continuation = (byte & 0xc0) == 0x80;
        const bool ascii_space = std::string_view(" \t\r\n").find(text.front()) !=
                                 std::string_view::npos;
        if (!continuation && !ascii_space) {
            ++count;
        }
        text.remove_prefix(1);
    }
    return count;
}

OcrPipeline::OcrPipeline(TextDetector &detector, TextRecognizer &recognizer, std::size_t rec_workers)
    : detector_(detector), recognizer_(recognizer), rec_workers_(rec_workers) {}

OcrPage OcrPipeline::recognize_image(const std::filesystem::path &image_path, OcrTimings *timings) {
    constexpr float min_rec_score = 0.80f;
    constexpr int min_local_crop_margin = 4;
    constexpr int long_line_aspect_ratio = 14;
    constexpr double short_box_max_score_drop = 0.04;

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
        return detector_.detect_quads(image.get(), page.image_width, page.image_height);
    });

    const auto recognize_crop = [&](const RgbImage &crop, const TextBox &detection,
                                    const OcrCropGeometry &geometry, bool from_local_detection,
                                    OcrTimings *worker_timings) {
        auto result = measure_stage(worker_timings ? &worker_timings->recognition : nullptr, [&] {
            return recognizer_.recognize_with_score(
                crop.pixels.data(), crop.width, crop.height,
                worker_timings ? &worker_timings->rec_detail : nullptr);
        });
        const bool accepted = !result.text.empty() && result.score >= min_rec_score;
        return OcrRecognition{
            detection, geometry, std::move(result.text), result.score, accepted,
            from_local_detection
        };
    };

    const ImagePreprocessor preprocessor;
    const auto rectify = [&](const DetectedTextRegion &region) {
        return preprocessor.rectify_text(image.get(), page.image_width, page.image_height, region.crop);
    };
    std::vector<std::vector<TextBox>> groups_by_region;
    groups_by_region.reserve(boxes.size());
    page.regions.reserve(boxes.size());
    for (const auto &box : boxes) {
        OcrRegion region{box.detection, {}, {}};
        const auto rectified = rectify(box);
        const auto &crop = rectified.image;
        const auto local_boxes = measure_stage(timings ? &timings->local_detection : nullptr, [&] {
            return detector_.detect_local(crop.pixels.data(), crop.width, crop.height);
        });

        for (const auto &local_box : local_boxes) {
            region.local_detections.push_back(to_image_box(local_box, rectified.crop_to_source, page));
        }
        groups_by_region.push_back(group_local_boxes(local_boxes));
        page.regions.push_back(std::move(region));
    }

    const auto recognize_region = [&](std::size_t index, OcrTimings *worker_timings) {
        auto &region = page.regions[index];
        const auto &box = region.detection;
        const auto rectified = rectify(boxes[index]);
        const auto &crop = rectified.image;
        std::vector<std::pair<int, int>> covered_spans;
        std::size_t local_character_count = 0;
        double local_score_sum = 0.0;
        for (const auto &local_box : groups_by_region[index]) {
            const int short_side = std::min(local_box.right - local_box.left, local_box.bottom - local_box.top);
            // 普通字号沿用原留边，大字多留一些，范围仍封顶在父裁图内。
            const int margin = min_local_crop_margin + std::max(0, short_side - 26) / 2;
            const int left = std::max(0, local_box.left - margin);
            const int top = std::max(0, local_box.top - margin);
            const int right = std::min(crop.width, local_box.right + margin);
            const int bottom = std::min(crop.height, local_box.bottom + margin);
            const auto local_crop = crop_rgb(crop.pixels.data(), crop.width, crop.height,
                                              left, top, right, bottom);
            const auto transform = child_to_source(rectified.crop_to_source, left, top);
            const auto quad = map_to_source(rectangle_quad(0, 0, local_crop.width, local_crop.height), transform, page);
            auto recognition = recognize_crop(
                local_crop, to_image_box(local_box, rectified.crop_to_source, page),
                make_crop_geometry(quad, local_crop, transform), true, worker_timings);
            if (recognition.accepted) {
                covered_spans.emplace_back(left, right);
                const auto count = non_space_characters(recognition.text);
                local_character_count += count;
                local_score_sum += static_cast<double>(recognition.rec_score) * count;
            }
            region.recognitions.push_back(std::move(recognition));
        }

        // 一级框的两端和相邻裁图之间都可能有未识别的笔画。
        const bool uncovered_text = !covered_spans.empty() &&
            has_uncovered_strokes(crop, covered_spans);
        if (covered_spans.empty() || uncovered_text) {
            auto parent = recognize_crop(crop, box, make_crop_geometry(boxes[index].crop, crop, rectified.crop_to_source),
                                         false, worker_timings);
            if (uncovered_text) {
                const bool long_line = crop.width / crop.height >= long_line_aspect_ratio;
                // 短框容易把图标认成额外字符，一级结果的分数应接近局部结果。
                const bool score_is_close = (parent.rec_score + short_box_max_score_drop) *
                    local_character_count >= local_score_sum;
                parent.accepted = parent.accepted &&
                    non_space_characters(parent.text) > local_character_count &&
                    (long_line || score_is_close);
                if (parent.accepted) {
                    for (auto &recognition : region.recognitions) {
                        recognition.accepted = false;
                    }
                }
            }
            region.recognitions.push_back(std::move(parent));
        }

    };

    if (page.regions.empty()) {
        return page;
    }
    using Clock = std::chrono::steady_clock;
    const auto rec_start = timings ? Clock::now() : Clock::time_point{};
    const auto worker_count = std::min(rec_workers_, page.regions.size());
    if (worker_count == 1) {
        for (std::size_t index = 0; index < page.regions.size(); ++index) {
            recognize_region(index, timings);
        }
    } else {
        // 任务只写入自己的一级框，完成顺序不影响原来的框编号。
        std::atomic<std::size_t> next_region{0};
        std::vector<OcrTimings> worker_timings(timings ? worker_count : 0);
        const auto work = [&](std::size_t worker) {
            auto *stats = timings ? &worker_timings[worker] : nullptr;
            for (;;) {
                const auto index = next_region.fetch_add(1, std::memory_order_relaxed);
                if (index >= page.regions.size()) {
                    return;
                }
                recognize_region(index, stats);
            }
        };
        std::vector<std::future<void>> workers;
        workers.reserve(worker_count - 1);
        for (std::size_t worker = 1; worker < worker_count; ++worker) {
            workers.push_back(std::async(std::launch::async, work, worker));
        }
        work(0);
        for (auto &worker : workers) {
            worker.get();
        }
        for (const auto &stats : worker_timings) {
            timings->recognition.elapsed += stats.recognition.elapsed;
            timings->recognition.calls += stats.recognition.calls;
            auto &total = timings->rec_detail;
            const auto &rec = stats.rec_detail;
            total.preprocessing += rec.preprocessing;
            total.inference += rec.inference;
            total.multi_window_inference += rec.multi_window_inference;
            total.decoding += rec.decoding;
            total.inference_calls += rec.inference_calls;
            total.multi_window_crops += rec.multi_window_crops;
        }
    }
    if (timings) {
        timings->recognition_wall = Clock::now() - rec_start;
    }

    return page;
}
