#include "ocr_translation_layout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

#include "ocr/result.h"

namespace {

struct Row {
    std::string text;
    std::optional<OcrRect> bounds;
};

using Region = std::vector<Row>;
constexpr std::string_view whitespace = " \t\r\n";

double height(const OcrRect &box) {
    return static_cast<double>(box.bottom) - box.top;
}

double width(const OcrRect &box) {
    return static_cast<double>(box.right) - box.left;
}

double vertical_step(const OcrRect &previous, const OcrRect &next) {
    return (static_cast<double>(next.top) + next.bottom - previous.top - previous.bottom) / 2;
}

std::optional<OcrRect> fragment_bounds(const OcrTextFragment &fragment) {
    if (fragment.geometry) {
        const auto &box = fragment.geometry->bounds;
        if (width(box) > 0 && height(box) > 0) {
            return box;
        }
    }
    return {};
}

std::vector<Row> split_row(const OcrTextLine &line) {
    if (line.text.find_first_not_of(whitespace) == std::string::npos) {
        return {};
    }
    if (line.fragments.empty() || std::any_of(line.fragments.begin(), line.fragments.end(),
                                              [](const auto &fragment) { return !fragment_bounds(fragment); })) {
        return {{line.text, {}}};
    }

    std::vector<Row> rows;
    for (const auto &fragment : line.fragments) {
        const auto box = *fragment_bounds(fragment);
        if (!rows.empty()) {
            auto &last = rows.back();
            auto &bounds = *last.bounds;
            const double gap = static_cast<double>(box.left) - bounds.right;
            // A wide horizontal gap can be a gutter inside an OCR line.
            if (gap <= 3.5 * std::max(height(bounds), height(box))) {
                last.text += ' ';
                last.text += fragment.text;
                bounds.left = std::min(bounds.left, box.left);
                bounds.top = std::min(bounds.top, box.top);
                bounds.right = std::max(bounds.right, box.right);
                bounds.bottom = std::max(bounds.bottom, box.bottom);
                continue;
            }
        }
        rows.push_back({fragment.text, box});
    }
    // Preserve the OCR backend's spacing when the line is a single group.
    if (rows.size() == 1) {
        rows.front().text = line.text;
    }
    return rows;
}

bool starts_list_item(std::string_view text) {
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) {
        return false;
    }
    text.remove_prefix(first);
    if (text.substr(0, 2) == "- " || text.substr(0, 2) == "* " || text.substr(0, 3) == u8"•") {
        return true;
    }
    const auto marker = text.find_first_not_of("0123456789");
    if (marker == 0 || marker == std::string_view::npos) {
        return false;
    }
    if (text[marker] == ')') {
        return true;
    }
    return text[marker] == '.' &&
           !(marker + 1 < text.size() && text[marker + 1] >= '0' && text[marker + 1] <= '9');
}

bool ends_sentence(std::string_view text) {
    const auto end = text.find_last_not_of(whitespace);
    return end != std::string_view::npos && std::string_view(".!?").find(text[end]) != std::string_view::npos;
}

bool continues_block(const Row &previous, const Row &next) {
    if (!previous.bounds || !next.bounds || starts_list_item(next.text) ||
        (starts_list_item(previous.text) && ends_sentence(previous.text))) {
        return false;
    }
    const auto &a = *previous.bounds;
    const auto &b = *next.bounds;
    const double line_height = std::max(height(a), height(b));
    // Close, similarly sized, aligned rows can be wraps. A short heading stays a separate block.
    const double shorter_height = std::min(height(a), height(b));
    return line_height <= 1.4 * shorter_height &&
           vertical_step(a, b) <= 3.35 * shorter_height &&
           std::abs(static_cast<double>(b.left) - a.left) <= 0.9 * line_height &&
           width(a) >= 0.55 * width(b);
}

std::size_t nearest_region(const std::vector<Region> &regions, const OcrRect &row) {
    std::size_t nearest = regions.size();
    double best_distance = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < regions.size(); ++index) {
        const auto &previous = regions[index].back().bounds;
        if (!previous) {
            continue;
        }
        const double line_height = std::max(height(*previous), height(row));
        const double gap = static_cast<double>(row.top) - previous->bottom;
        const double left_shift = std::abs(static_cast<double>(row.left) - previous->left);
        const double row_step = vertical_step(*previous, row);
        if (row_step <= 0.5 * line_height || gap > 5.0 * line_height || left_shift > 1.7 * line_height) {
            continue;
        }
        const double distance = left_shift + row_step;
        if (distance < best_distance) {
            best_distance = distance;
            nearest = index;
        }
    }
    return nearest;
}

} // namespace

std::vector<std::vector<std::string>> make_ocr_translation_regions(const std::vector<OcrTextLine> &lines) {
    std::vector<Region> regions;
    for (const auto &line : lines) {
        for (auto &row : split_row(line)) {
            auto index = regions.size();
            if (row.bounds) {
                index = nearest_region(regions, *row.bounds);
            } else if (!regions.empty() && !regions.back().back().bounds) {
                --index;
            }
            if (index == regions.size()) {
                regions.emplace_back();
            }
            regions[index].push_back(std::move(row));
        }
    }

    std::vector<std::vector<std::string>> result;
    result.reserve(regions.size());
    for (const auto &region : regions) {
        auto &blocks = result.emplace_back();
        for (std::size_t index = 0; index < region.size(); ++index) {
            const auto &row = region[index];
            if (index > 0 && continues_block(region[index - 1], row)) {
                blocks.back() += ' ';
                blocks.back() += row.text;
            } else {
                blocks.push_back(row.text);
            }
        }
    }
    return result;
}
