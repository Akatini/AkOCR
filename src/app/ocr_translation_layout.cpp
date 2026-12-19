#include "ocr_translation_layout.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "ocr/result.h"
#include "translation/context.h"
#include "translation/text_policy.h"

namespace {

struct Row {
    std::string text;
    std::optional<OcrRect> bounds;
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    bool rejoined = false;
    translation_text::Script script = translation_text::Script::other;
};

using Region = std::vector<Row>;
struct Block {
    std::string text;
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    std::size_t blank_lines_before;
};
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

bool has_paragraph_gap(const OcrRect &previous, const OcrRect &next) {
    return static_cast<double>(next.top) - previous.bottom >= 0.65 * std::min(height(previous), height(next));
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

void extend_bounds(OcrRect &bounds, const OcrRect &box) {
    bounds.left = std::min(bounds.left, box.left);
    bounds.top = std::min(bounds.top, box.top);
    bounds.right = std::max(bounds.right, box.right);
    bounds.bottom = std::max(bounds.bottom, box.bottom);
}

std::vector<Row> split_row(const OcrTextLine &line, std::size_t line_index, const std::vector<bool> &excluded) {
    if (line.text.find_first_not_of(whitespace) == std::string::npos) {
        return {};
    }
    std::vector<TextBaselineFragment> included;
    for (std::size_t index = 0; index < line.fragments.size(); ++index) {
        if (!excluded[index]) {
            included.push_back({line_index, index});
        }
    }
    if (!line.fragments.empty() && included.empty()) {
        return {};
    }
    const bool entire_line = included.size() == line.fragments.size();
    if (line.fragments.empty() || std::any_of(included.begin(), included.end(), [&](const auto &ref) {
        return !fragment_bounds(line.fragments[ref.fragment_index]);
    })) {
        Row row{entire_line ? line.text : std::string{}, {}, line_index, included};
        if (!entire_line) {
            for (const auto &ref : included) {
                if (!row.text.empty()) {
                    row.text += ' ';
                }
                row.text += line.fragments[ref.fragment_index].text;
            }
        }
        return {std::move(row)};
    }

    std::vector<Row> rows;
    for (const auto &ref : included) {
        const auto &fragment = line.fragments[ref.fragment_index];
        const auto box = *fragment_bounds(fragment);
        if (!rows.empty()) {
            auto &last = rows.back();
            auto &bounds = *last.bounds;
            const double gap = static_cast<double>(box.left) - bounds.right;
            // A wide horizontal gap can be a gutter inside an OCR line.
            if (gap <= 3.5 * std::max(height(bounds), height(box))) {
                last.text += ' ';
                last.text += fragment.text;
                extend_bounds(bounds, box);
                last.fragments.push_back(ref);
                continue;
            }
        }
        rows.push_back({fragment.text, box, line_index, {ref}});
    }
    // Preserve the OCR backend's spacing when the line is a single group.
    if (entire_line && rows.size() == 1) {
        rows.front().text = line.text;
    }
    return rows;
}

std::vector<std::vector<Row>> make_rows(const std::vector<OcrTextLine> &lines,
                                        const std::vector<TextBaseline> &baselines) {
    std::vector<std::vector<Row>> rows(lines.size());
    std::vector<std::vector<bool>> excluded;
    for (const auto &line : lines) {
        excluded.emplace_back(line.fragments.size());
    }
    for (const auto &baseline : baselines) {
        const auto line_index = baseline.line_index;
        if (std::none_of(baseline.fragments.begin(), baseline.fragments.end(), [&](const auto &ref) {
            return ref.line_index != line_index;
        })) {
            continue;
        }
        Row row{{}, {}, line_index, baseline.fragments, true};
        for (const auto &ref : baseline.fragments) {
            const auto &fragment = lines[ref.line_index].fragments[ref.fragment_index];
            const auto box = fragment_bounds(fragment);
            if (box && row.bounds) {
                extend_bounds(*row.bounds, *box);
            } else if (box) {
                row.bounds = box;
            }
            if (!row.text.empty()) {
                row.text += ' ';
            }
            row.text += fragment.text;
            excluded[ref.line_index][ref.fragment_index] = true;
        }
        rows[line_index].push_back(std::move(row));
    }
    for (std::size_t index = 0; index < lines.size(); ++index) {
        for (auto &row : split_row(lines[index], index, excluded[index])) {
            rows[index].push_back(std::move(row));
        }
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

bool ends_cjk_sentence(std::string_view text) {
    const auto end = text.find_last_not_of(whitespace);
    if (end == std::string_view::npos || end < 2) {
        return false;
    }
    const auto punctuation = text.substr(end - 2, 3);
    return punctuation == u8"。" || punctuation == u8"！" || punctuation == u8"？";
}

bool ends_sentence(std::string_view text) {
    const auto end = text.find_last_not_of(whitespace);
    return end != std::string_view::npos &&
           (std::string_view(".!?").find(text[end]) != std::string_view::npos || ends_cjk_sentence(text));
}

bool continues_block(const Row &previous, const Row &next) {
    if (!previous.bounds || !next.bounds || previous.rejoined || next.rejoined || starts_list_item(next.text) ||
        (starts_list_item(previous.text) && ends_sentence(previous.text))) {
        return false;
    }
    if (previous.script != next.script && previous.script != translation_text::Script::other &&
        next.script != translation_text::Script::other) {
        return false;
    }
    const auto &a = *previous.bounds;
    const auto &b = *next.bounds;
    const double line_height = std::max(height(a), height(b));
    // Close, similarly sized, aligned rows can be wraps. A short heading stays a separate block.
    const double shorter_height = std::min(height(a), height(b));
    const bool ends_cjk = ends_cjk_sentence(previous.text);
    const double gap = static_cast<double>(b.top) - a.bottom;
    const auto first = next.text.find_first_not_of(whitespace);
    const bool starts_uppercase = first != std::string::npos && next.text[first] >= 'A' && next.text[first] <= 'Z';
    // Estimated boxes can include some of the visual gap. A sentence boundary is additional evidence.
    const bool ends_latin_sentence = !ends_cjk && ends_sentence(previous.text);
    if ((gap >= line_height && (starts_uppercase || ends_latin_sentence)) ||
        (starts_uppercase && ends_latin_sentence && has_paragraph_gap(a, b))) {
        return false;
    }
    const bool ends_before_short_row = ends_cjk && width(b) < 0.55 * width(a);
    // The detector's boxes can cover a smaller fraction of ideographs than their line pitch.
    const double max_row_step = ends_cjk ? 3.9 : 3.35;
    return line_height <= 1.4 * shorter_height &&
           vertical_step(a, b) <= max_row_step * shorter_height &&
           std::abs(static_cast<double>(b.left) - a.left) <= 0.9 * line_height &&
           width(a) >= 0.55 * width(b) && !ends_before_short_row;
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

std::vector<std::vector<Block>> make_regions(const std::vector<OcrTextLine> &lines,
                                             const std::vector<TextBaseline> &baselines) {
    std::vector<std::size_t> blank_lines_before(lines.size() + 1);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const bool blank = lines[index].text.find_first_not_of(whitespace) == std::string::npos;
        blank_lines_before[index + 1] = blank_lines_before[index] + blank;
    }
    std::vector<Region> regions;
    for (auto &line : make_rows(lines, baselines)) {
        for (auto &row : line) {
            row.script = translation_text::script(row.text);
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

    std::vector<std::vector<Block>> result;
    result.reserve(regions.size());
    const Row *previous = nullptr;
    for (const auto &region : regions) {
        auto &blocks = result.emplace_back();
        for (const auto &row : region) {
            std::size_t blanks = 0;
            if (previous && previous->line_index < row.line_index) {
                blanks = blank_lines_before[row.line_index] - blank_lines_before[previous->line_index + 1];
            }
            if (!blocks.empty() && blanks == 0 && continues_block(*previous, row)) {
                auto &block = blocks.back();
                block.text += ' ';
                block.text += row.text;
                block.fragments.insert(block.fragments.end(), row.fragments.begin(), row.fragments.end());
            } else {
                if (blanks == 0 && previous && previous->bounds && row.bounds &&
                    has_paragraph_gap(*previous->bounds, *row.bounds) &&
                    !(starts_list_item(previous->text) && starts_list_item(row.text))) {
                    blanks = 1;
                }
                blocks.push_back({row.text, row.line_index, row.fragments, blanks});
            }
            previous = &row;
        }
    }
    return result;
}

} // namespace

std::vector<TranslatedOcrBlock> translate_ocr_blocks(const OcrResult &recognition,
                                                     const std::vector<TextBaseline> &baselines,
                                                     std::string_view target_language,
                                                     const TranslationEngine &translator, std::size_t max_context_bytes,
                                                     TranslationRequestCounts *counts) {
    if (target_language.find_first_not_of(whitespace) == std::string_view::npos) {
        throw std::invalid_argument("target language must not be blank");
    }
    std::vector<TranslatedOcrBlock> result;
    auto regions = make_regions(recognition.text_lines, baselines);
    for (auto &region : regions) {
        std::vector<std::string> texts;
        texts.reserve(region.size());
        for (auto &block : region) {
            texts.push_back(std::move(block.text));
        }
        const TranslationContext context(std::move(texts), max_context_bytes);
        auto translations = translator.translate_region(context, target_language, counts);
        for (std::size_t index = 0; index < region.size(); ++index) {
            auto &block = region[index];
            result.push_back({block.line_index, std::move(block.fragments), context.fragment(index),
                              std::move(translations[index]), block.blank_lines_before});
        }
    }
    return result;
}

std::string format_translated_ocr_text(const std::vector<TranslatedOcrBlock> &blocks) {
    std::string text;
    for (const auto &block : blocks) {
        if (!text.empty()) {
            text.append(1 + block.blank_lines_before, '\n');
        }
        text += block.translated;
    }
    return text;
}
