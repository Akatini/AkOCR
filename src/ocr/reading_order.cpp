#include "reading_order.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>
#include <utility>

static const OcrRecognition &recognition_at(const OcrPage &page, const OcrTextRef &ref) {
    return page.regions.at(ref.region_index).recognitions.at(ref.recognition_index);
}

static std::string_view trim_text(std::string_view text) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(whitespace);
    return text.substr(first, last - first + 1);
}

static int center_y(const TextBox &box) {
    return box.top + (box.bottom - box.top) / 2;
}

std::vector<OcrLine> reading_order(const OcrPage &page) {
    std::vector<OcrTextRef> refs;
    for (std::size_t i = 0; i < page.regions.size(); ++i) {
        const auto &recognitions = page.regions[i].recognitions;
        for (std::size_t j = 0; j < recognitions.size(); ++j) {
            const auto &recognition = recognitions[j];
            if (recognition.accepted && !trim_text(recognition.text).empty()) {
                refs.push_back({i, j});
            }
        }
    }

    // 使用检测框判断位置，避免裁剪时额外留的边距影响归行。
    const auto box_at = [&page](const OcrTextRef &ref) -> const TextBox & {
        return recognition_at(page, ref).detection;
    };
    std::stable_sort(refs.begin(), refs.end(), [&](const OcrTextRef &a, const OcrTextRef &b) {
        return center_y(box_at(a)) < center_y(box_at(b));
    });

    struct Row {
        TextBox anchor;
        OcrLine refs;
    };

    std::vector<Row> rows;
    for (const auto &ref : refs) {
        const auto &box = box_at(ref);
        Row *closest = nullptr;
        int closest_distance = 0;
        for (auto &row : rows) {
            const auto &anchor = row.anchor;
            const int overlap = std::min(box.bottom, anchor.bottom) - std::max(box.top, anchor.top);
            const int shorter_height = std::min(box.bottom - box.top, anchor.bottom - anchor.top);
            if (overlap < (shorter_height + 1) / 2) {
                continue;
            }

            const int distance = std::abs(center_y(box) - center_y(anchor));
            if (!closest || distance < closest_distance) {
                closest = &row;
                closest_distance = distance;
            }
        }

        if (closest) {
            closest->refs.push_back(ref);
        } else {
            // 新行按从上到下的顺序出现，首框保留为该行的参照。
            rows.push_back({box, {ref}});
        }
    }

    std::vector<OcrLine> lines;
    lines.reserve(rows.size());
    for (auto &row : rows) {
        std::stable_sort(row.refs.begin(), row.refs.end(), [&](const OcrTextRef &a, const OcrTextRef &b) {
            return box_at(a).left < box_at(b).left;
        });
        lines.push_back(std::move(row.refs));
    }
    return lines;
}

std::vector<OcrTextLine> make_text_lines(const OcrPage &page, const std::vector<OcrLine> &lines) {
    std::vector<OcrTextLine> result;
    result.reserve(lines.size());
    for (const auto &line : lines) {
        OcrTextLine row;
        for (const auto &ref : line) {
            const auto &recognition = recognition_at(page, ref);
            const auto text = trim_text(recognition.text);
            if (text.empty()) {
                continue;
            }
            if (!row.text.empty()) {
                row.text += ' ';
            }
            row.text.append(text);
            const auto &box = recognition.detection;
            OcrTextFragment fragment{std::string(text), OcrGeometry{
                {box.left, box.top, box.right, box.bottom}, box.polygon, recognition.geometry_source
            }, {}, {}, recognition.crop};
            if (box.score >= 0.0f) {
                fragment.detection_score = box.score;
            }
            if (recognition.rec_score >= 0.0f) {
                fragment.recognition_score = recognition.rec_score;
            }
            row.fragments.push_back(std::move(fragment));
        }
        if (!row.fragments.empty()) {
            result.push_back(std::move(row));
        }
    }
    return result;
}

std::string join_text_lines(const std::vector<OcrTextLine> &lines) {
    std::string text;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i != 0) {
            text += '\n';
        }
        text += lines[i].text;
    }
    return text;
}
