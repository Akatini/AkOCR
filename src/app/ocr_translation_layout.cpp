#include "ocr_translation_layout.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "ocr/result.h"
#include "translation/context.h"
#include "translation/text_policy.h"

namespace {

struct LeadingMarker {
    int left;
    int gap_center;
    int text_left;
};

struct Row {
    std::string text;
    std::optional<OcrRect> bounds;
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    bool rejoined = false;
    translation_text::Script script = translation_text::Script::other;
    std::optional<LeadingMarker> marker;
    std::optional<LeadingMarker> tree_marker;
    bool list_row = false;
    bool preserve = false;
    std::optional<std::size_t> directory_tree;
};

using Region = std::vector<Row>;
struct Block {
    std::string text;
    std::size_t line_index;
    std::vector<TextBaselineFragment> fragments;
    std::size_t blank_lines_before;
    std::optional<int> content_left;
    bool preserve;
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

std::optional<LeadingMarker> find_leading_marker(const Row &row, const RgbImage &source,
                                               const std::vector<OcrTextLine> &lines,
                                               double minimum_background = 0.45) {
    if (!row.bounds || row.rejoined || std::any_of(row.fragments.begin(), row.fragments.end(), [&](const auto &ref) {
        const auto &geometry = lines[ref.line_index].fragments[ref.fragment_index].geometry;
        return geometry && std::abs(geometry->angle_degrees().value_or(0)) > 8;
    })) {
        return {};
    }
    const auto &box = *row.bounds;
    const double h = height(box);
    const int first = std::max(0, box.left - static_cast<int>(5.2 * h));
    const int last = std::min(box.right, box.left + static_cast<int>(2.4 * h));
    const int top = std::max(0, box.top - static_cast<int>(0.2 * h));
    const int bottom = std::min(source.height, box.bottom + static_cast<int>(0.2 * h));
    if (last <= first || bottom <= top || last > source.width) {
        return {};
    }
    const auto pixel = [&](int x, int y) {
        return source.pixels.data() + (static_cast<std::size_t>(y) * source.width + x) * 3;
    };
    // Use the dominant local background, then project foreground coverage onto columns.
    std::unordered_map<unsigned, int> histogram;
    unsigned background = 0;
    int frequency = 0;
    int samples = 0;
    for (int y = top; y < bottom; ++y) {
        const int weight = y < box.top || y >= box.bottom ? 3 : 1;
        samples += weight * (last - first);
        for (int x = first; x < last; ++x) {
            const auto *rgb = pixel(x, y);
            const unsigned color = ((rgb[0] >> 3) << 10) | ((rgb[1] >> 3) << 5) | (rgb[2] >> 3);
            if (const int count = histogram[color] += weight; count > frequency) {
                frequency = count;
                background = color;
            }
        }
    }
    if (frequency < minimum_background * samples) {
        return {};
    }
    const int red = ((background >> 10) & 31) * 8 + 4;
    const int green = ((background >> 5) & 31) * 8 + 4;
    const int blue = (background & 31) * 8 + 4;
    const auto is_foreground = [&](int x, int y) {
        const auto *rgb = pixel(x, y);
        return std::max({std::abs(rgb[0] - red), std::abs(rgb[1] - green), std::abs(rgb[2] - blue)}) >= 24;
    };
    const int marker_top = std::max(0, box.top - static_cast<int>(0.65 * h));
    const int marker_bottom = std::min(source.height, box.bottom + static_cast<int>(0.65 * h));
    std::vector<bool> ink(last - first);
    for (int x = first; x < last; ++x) {
        int foreground = 0;
        // Icons are often taller than the text core, so look farther above and below on the left.
        const bool before_text = x < box.left - 0.4 * h;
        for (int y = before_text ? marker_top : top; y < (before_text ? marker_bottom : bottom); ++y) {
            foreground += is_foreground(x, y);
        }
        ink[x - first] = foreground >= std::max(2, static_cast<int>(0.1 * h));
    }
    const auto blank_row_exists = [&](int left, int right, int begin, int end) {
        for (int y = begin; y < end; ++y) {
            int x = left;
            while (x < right && !is_foreground(x, y)) {
                ++x;
            }
            if (x == right) {
                return true;
            }
        }
        return false;
    };
    auto start = std::find(ink.begin(), ink.end(), true);
    for (auto gap = std::find(start, ink.end(), false); gap != ink.end();) {
        const auto text = std::find(gap, ink.end(), true);
        const int marker_left = first + static_cast<int>(start - ink.begin());
        if (text == ink.end() || marker_left > box.left + 0.15 * h) {
            break;
        }
        const double marker_width = gap - start;
        const double gap_width = text - gap;
        const int text_left = first + static_cast<int>(text - ink.begin());
        if (marker_width >= 0.4 * h && marker_width <= 2.8 * h && gap_width >= 0.25 * h && gap_width <= 2.6 * h &&
            text_left >= box.left - 2.6 * h && box.right - text_left >= 0.7 * h) {
            const int marker_right = first + static_cast<int>(gap - ink.begin());
            const int before = std::max(0, box.top - static_cast<int>(1.3 * h));
            const int after = std::min(source.height, box.bottom + static_cast<int>(1.3 * h));
            // Reject panel borders and other strokes that continue above or below the row.
            if (blank_row_exists(marker_left, marker_right, before, box.top) &&
                blank_row_exists(marker_left, marker_right, box.bottom, after)) {
                return LeadingMarker{marker_left, text_left - static_cast<int>((text - gap + 1) / 2), text_left};
            }
        }
        if (gap_width >= 0.25 * h || marker_width >= 2.8 * h) {
            start = text;
        }
        gap = std::find(text, ink.end(), false);
    }
    return {};
}

std::string_view trimmed(std::string_view text) {
    const auto start = text.find_first_not_of(whitespace);
    return start == std::string_view::npos ? std::string_view{} :
        text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

bool filename_shape(std::string_view text) {
    text = trimmed(text);
    return !text.empty() && text.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string_view::npos &&
        text.find_first_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string_view::npos;
}

bool has_file_extension(std::string_view text) {
    text = trimmed(text);
    const auto dot = text.find_last_of('.');
    return dot != std::string_view::npos && dot + 1 < text.size() && filename_shape(text.substr(dot + 1));
}

bool plausible_file_name(std::string_view text) {
    text = trimmed(text);
    return !text.empty() && text.size() <= 128 && text.find_first_of("<>:\"/\\|?*\r\n\t") == std::string_view::npos &&
           std::count(text.begin(), text.end(), ' ') <= 3;
}

bool markers_align(const Row &a, const Row &b) {
    if (!a.marker || !b.marker) {
        return false;
    }
    const double h = std::max(height(*a.bounds), height(*b.bounds));
    return std::abs(a.marker->left - b.marker->left) <= 0.65 * h &&
           std::abs(a.marker->text_left - b.marker->text_left) <= 0.5 * h &&
           vertical_step(*a.bounds, *b.bounds) <= 5.0 * h;
}

void classify_lists(Region &region) {
    for (auto first = region.begin(); first != region.end();) {
        auto end = std::next(first);
        while (end != region.end() && markers_align(*std::prev(end), *end)) {
            ++end;
        }
        const auto size = end - first;
        if (size >= 2) {
            // A run of short names with multiple file extensions distinguishes a directory listing from a menu.
            const auto names = std::count_if(first, end, [](const Row &row) { return filename_shape(row.text); });
            const auto files = std::count_if(first, end, [](const Row &row) { return has_file_extension(row.text); });
            const bool directory = size >= 3 && names * 4 >= size * 3 && files >= 2;
            const bool outside_text = std::any_of(first, end, [](const Row &row) {
                return row.bounds->left - row.marker->left > 0.4 * height(*row.bounds);
            });
            if (directory || outside_text) {
                for (auto item = first; item != end; ++item) {
                    item->list_row = true;
                    item->preserve = directory && plausible_file_name(item->text);
                }
            }
        }
        first = end;
    }
}

bool starts_count_label(std::string_view text) {
    text = trimmed(text);
    const auto end = text.find_first_not_of("0123456789");
    if (end == 0 || end == std::string_view::npos) {
        return false;
    }
    const auto label = trimmed(text.substr(end));
    if (label.empty() || label.front() == '.' || label.front() == ')') {
        return false;
    }
    // Count labels contain few words. The layout check also limits their visual width.
    return std::count(label.begin(), label.end(), ' ') <= 3 && std::string_view(",.!?:").find(label.back()) ==
           std::string_view::npos;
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

bool has_row_divider(const RgbImage &source, const OcrRect &a, const OcrRect &b) {
    const int left = std::max(0, std::min(a.left, b.left));
    const int right = std::min(source.width, std::max(a.right, b.right));
    const int top = std::max(2, a.bottom + 2);
    const int bottom = std::min(source.height - 2, b.top - 1);
    if (right - left < 4 * std::min(height(a), height(b)) || top >= bottom) {
        return false;
    }
    const auto pixel = [&](int x, int y) {
        return source.pixels.data() + (static_cast<std::size_t>(y) * source.width + x) * 3;
    };
    const auto differs = [](const unsigned char *a, const unsigned char *b) {
        return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])}) >= 6;
    };
    constexpr int samples = 24;
    for (int y = top; y < bottom; ++y) {
        int strokes = 0;
        for (int i = 0; i < samples; ++i) {
            const int x = left + static_cast<int>(static_cast<double>(right - left) * (i + 0.5) / samples);
            const auto *at = pixel(x, y);
            strokes += differs(at, pixel(x, y - 2)) && differs(at, pixel(x, y + 2));
        }
        if (strokes >= 22) {
            return true;
        }
    }
    return false;
}

std::string_view tree_entry_name(std::string_view text) {
    text = trimmed(text);
    for (const std::string_view mark : {u8"□", u8"▪", u8"▸", u8"▾"}) {
        if (text.substr(0, mark.size()) == mark) {
            return trimmed(text.substr(mark.size()));
        }
    }
    return text;
}

bool has_tree_marker(const Row &row) {
    if (!row.tree_marker) {
        return false;
    }
    const auto &marker = *row.tree_marker;
    const double h = height(*row.bounds);
    if (tree_entry_name(row.text) != trimmed(row.text)) {
        return std::abs(row.bounds->left - marker.left) <= 0.65 * h && marker.text_left - marker.left >= h;
    }
    return row.bounds->left - marker.left >= 0.6 * h &&
           std::abs(row.bounds->left - marker.text_left) <= 0.85 * h;
}

bool has_icon_at(const RgbImage &source, const OcrRect &text, const LeadingMarker &marker, double scale) {
    const int top = std::max(0, text.top - static_cast<int>(0.55 * scale));
    const int bottom = std::min(source.height, text.bottom + static_cast<int>(0.55 * scale));
    const int end = marker.gap_center - 1;
    if (marker.left < 0 || end <= marker.left || marker.gap_center >= source.width ||
        marker.gap_center >= text.left) {
        return false;
    }
    int columns = 0;
    for (int x = marker.left; x < end; ++x) {
        int contrast = 0;
        for (int y = top; y < bottom; ++y) {
            const auto *line = source.pixels.data() + static_cast<std::size_t>(y) * source.width * 3;
            const auto *ink = line + x * 3;
            const auto *background = line + marker.gap_center * 3;
            contrast += std::max({std::abs(ink[0] - background[0]), std::abs(ink[1] - background[1]),
                                  std::abs(ink[2] - background[2])}) >= 24;
        }
        columns += contrast >= 2;
    }
    return columns >= 0.35 * scale;
}

void classify_directory_trees(std::vector<std::vector<Row>> &rows, const RgbImage &source) {
    std::vector<Row *> ordered;
    for (auto &line : rows) {
        for (auto &row : line) {
            if (row.bounds && !row.rejoined && width(*row.bounds) >= 0.9 * height(*row.bounds)) {
                ordered.push_back(&row);
            }
        }
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const Row *a, const Row *b) {
        return vertical_step(*a->bounds, *b->bounds) > 0;
    });

    struct Level {
        int left;
        std::optional<LeadingMarker> marker;
    };
    struct Entry {
        Row *row;
        std::size_t level;
        bool marked;
    };
    std::size_t tree_id = 0;
    for (auto root = ordered.begin(); root != ordered.end(); ++root) {
        auto &first = **root;
        const auto first_name = tree_entry_name(first.text);
        if (first.directory_tree || !has_tree_marker(first) || !plausible_file_name(first_name) ||
            has_file_extension(first_name) || starts_list_item(first.text)) {
            continue;
        }
        const double scale = height(*first.bounds);
        const int origin = first.tree_marker->text_left;
        const double tolerance = 0.7 * scale;
        std::vector<Level> levels{{origin, first.tree_marker}};
        std::vector<Entry> entries{{&first, 0, true}};
        double shortest_step = 5.5 * scale;
        for (auto candidate = std::next(root); candidate != ordered.end(); ++candidate) {
            auto &row = **candidate;
            const auto &last = *entries.back().row;
            const double step = vertical_step(*last.bounds, *row.bounds);
            if (step > std::min(5.5 * scale, 1.7 * shortest_step)) {
                break;
            }
            const auto name = tree_entry_name(row.text);
            const bool marked = has_tree_marker(row);
            int left = marked ? row.tree_marker->text_left : row.bounds->left;
            if (!marked && name != trimmed(row.text)) {
                const auto known = std::find_if(levels.begin(), levels.end(), [&](const Level &level) {
                    return level.marker && std::abs(row.bounds->left - level.marker->left) <= tolerance;
                });
                if (known != levels.end()) {
                    left = known->left;
                }
            }
            if (left < origin - tolerance || left > origin + 14 * scale || step < 0.8 * scale) {
                continue;
            }
            const auto previous_left = levels[entries.back().level].left;
            if (row.directory_tree || !plausible_file_name(name) || starts_list_item(row.text) ||
                row.bounds->right - left > 20 * scale) {
                break;
            }
            auto level = std::find_if(levels.begin(), levels.end(), [&](const Level &known) {
                return std::abs(left - known.left) <= tolerance;
            });
            const bool confirmed_icon = marked || (level != levels.end() && level->marker &&
                has_icon_at(source, *row.bounds, *level->marker, scale));
            if (!confirmed_icon && has_row_divider(source, *last.bounds, *row.bounds)) {
                break;
            }
            const auto depth = static_cast<std::size_t>(level - levels.begin());
            if (level == levels.end()) {
                const auto indent = left - previous_left;
                if (indent < 1.15 * scale || indent > 4.5 * scale || has_file_extension(tree_entry_name(last.text))) {
                    break;
                }
                levels.push_back({left, marked ? row.tree_marker : std::nullopt});
            } else {
                if (level->left > previous_left + tolerance && has_file_extension(tree_entry_name(last.text))) {
                    break;
                }
                if (marked && !level->marker) {
                    level->marker = row.tree_marker;
                }
            }
            shortest_step = std::min(shortest_step, step);
            entries.push_back({&row, depth, confirmed_icon});
        }

        // A missing marker in a highlighted or crowded row can be checked in the established icon column.
        const auto end = std::find_if(entries.begin(), entries.end(), [&](const Entry &entry) {
            const auto &marker = levels[entry.level].marker;
            if (entry.marked || !marker) {
                return !entry.marked;
            }
            auto bounds = *entry.row->bounds;
            if (tree_entry_name(entry.row->text) != trimmed(entry.row->text)) {
                bounds.left = marker->text_left;
            }
            return !has_icon_at(source, bounds, *marker, scale);
        });
        const auto nested_files = std::count_if(entries.begin(), end, [](const Entry &entry) {
            return entry.level > 0 && entry.marked && has_file_extension(tree_entry_name(entry.row->text));
        });
        if (end - entries.begin() < 4 || nested_files < 2) {
            continue;
        }
        for (auto entry = entries.begin(); entry != end; ++entry) {
            entry->row->directory_tree = tree_id;
            entry->row->list_row = true;
            entry->row->preserve = true;
            entry->row->text = tree_entry_name(entry->row->text);
        }
        ++tree_id;
    }
}

bool continues_block(const Row &previous, const Row &next, const RgbImage &source,
                     double typical_right, double typical_step) {
    if (!previous.bounds || !next.bounds || previous.rejoined || next.rejoined ||
        previous.list_row || next.list_row || starts_list_item(next.text) ||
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
    if (width(a) <= 12 * line_height && width(b) <= 12 * line_height &&
        starts_count_label(previous.text) && starts_count_label(next.text)) {
        return false;
    }
    const auto first = next.text.find_first_not_of(whitespace);
    const bool starts_uppercase = first != std::string::npos && next.text[first] >= 'A' && next.text[first] <= 'Z';
    // Estimated boxes can include some of the visual gap. A sentence boundary is additional evidence.
    const bool ends_latin_sentence = !ends_cjk && ends_sentence(previous.text);
    const double unused_width = typical_right - a.right;
    if (unused_width > 2 * line_height && unused_width > 0.35 * width(a) &&
        (ends_sentence(previous.text) || starts_uppercase)) {
        return false;
    }
    if ((gap >= line_height && (starts_uppercase || ends_latin_sentence)) ||
        (starts_uppercase && ends_latin_sentence && has_paragraph_gap(a, b))) {
        return false;
    }
    const bool ends_before_short_row = ends_cjk && width(b) < 0.55 * width(a);
    // The detector's boxes can cover a smaller fraction of ideographs than their line pitch.
    const double max_row_step = std::max(ends_cjk ? 3.9 : 3.35, std::min(4.4, 1.12 * typical_step));
    return line_height <= 1.4 * shorter_height &&
           vertical_step(a, b) <= max_row_step * shorter_height &&
           std::abs(static_cast<double>(b.left) - a.left) <= 0.9 * line_height &&
           width(a) >= 0.55 * width(b) && !ends_before_short_row && !has_row_divider(source, a, b);
}

double typical_line_step(const Region &region) {
    std::vector<double> samples;
    for (std::size_t index = 1; index < region.size(); ++index) {
        const auto &previous = region[index - 1];
        const auto &next = region[index];
        if (!previous.bounds || !next.bounds || previous.list_row || next.list_row ||
            previous.rejoined || next.rejoined || starts_list_item(next.text)) {
            continue;
        }
        const auto &a = *previous.bounds;
        const auto &b = *next.bounds;
        const double shorter = std::min(height(a), height(b));
        const double step = vertical_step(a, b) / shorter;
        if (std::max(height(a), height(b)) <= 1.4 * shorter && step >= 1 && step <= 4.4 &&
            std::abs(static_cast<double>(a.left) - b.left) <= 0.9 * shorter) {
            samples.push_back(step);
        }
    }
    if (samples.size() < 2) {
        return 0;
    }
    std::sort(samples.begin(), samples.end());
    return samples[(samples.size() - 1) / 2];
}

std::size_t nearest_region(const std::vector<Region> &regions, const Row &entry) {
    const auto &row = *entry.bounds;
    std::size_t nearest = regions.size();
    double best_distance = std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < regions.size(); ++index) {
        const auto &last = regions[index].back();
        const auto &previous = last.bounds;
        if (!previous || last.directory_tree) {
            continue;
        }
        const double line_height = std::max(height(*previous), height(row));
        const double gap = static_cast<double>(row.top) - previous->bottom;
        const bool aligned = markers_align(last, entry);
        const int left = aligned ? entry.marker->text_left : row.left;
        const int previous_left = aligned ? last.marker->text_left : previous->left;
        const double left_shift = std::abs(static_cast<double>(left) - previous_left);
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
                                             const RgbImage &source, const std::vector<TextBaseline> &baselines) {
    std::vector<std::size_t> blank_lines_before(lines.size() + 1);
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const bool blank = lines[index].text.find_first_not_of(whitespace) == std::string::npos;
        blank_lines_before[index + 1] = blank_lines_before[index] + blank;
    }
    auto rows = make_rows(lines, baselines);
    for (auto &line : rows) {
        for (auto &row : line) {
            row.script = translation_text::script(row.text);
            if (!starts_list_item(row.text)) {
                row.marker = find_leading_marker(row, source, lines);
                if (plausible_file_name(tree_entry_name(row.text))) {
                    row.tree_marker = row.marker;
                    if (!has_tree_marker(row)) {
                        row.tree_marker = find_leading_marker(row, source, lines, 0.32);
                    }
                }
            }
        }
    }
    classify_directory_trees(rows, source);
    std::vector<Region> regions;
    std::unordered_map<std::size_t, std::size_t> tree_regions;
    for (auto &line : rows) {
        for (auto &row : line) {
            auto index = regions.size();
            if (row.directory_tree) {
                index = tree_regions.emplace(*row.directory_tree, index).first->second;
            } else if (row.bounds) {
                index = nearest_region(regions, row);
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
    for (auto &region : regions) {
        if (!region.front().directory_tree) {
            classify_lists(region);
        }
        std::vector<int> right_edges;
        for (const auto &row : region) {
            if (row.bounds && !row.list_row && !row.rejoined) {
                right_edges.push_back(row.bounds->right);
            }
        }
        std::sort(right_edges.begin(), right_edges.end());
        const auto typical_right = right_edges.empty() ? 0 : right_edges[(right_edges.size() - 1) * 3 / 4];
        const auto typical_step = typical_line_step(region);
        auto &blocks = result.emplace_back();
        for (const auto &row : region) {
            std::size_t blanks = 0;
            if (previous && previous->line_index < row.line_index) {
                blanks = blank_lines_before[row.line_index] - blank_lines_before[previous->line_index + 1];
            }
            if (!blocks.empty() && blanks == 0 && continues_block(*previous, row, source, typical_right, typical_step)) {
                auto &block = blocks.back();
                block.text += ' ';
                block.text += row.text;
                block.fragments.insert(block.fragments.end(), row.fragments.begin(), row.fragments.end());
            } else {
                if (blanks == 0 && previous && previous->bounds && row.bounds &&
                    (!row.directory_tree || row.directory_tree != previous->directory_tree) &&
                    has_paragraph_gap(*previous->bounds, *row.bounds) &&
                    !(starts_list_item(previous->text) && starts_list_item(row.text))) {
                    blanks = 1;
                }
                blocks.push_back({row.text, row.line_index, row.fragments, blanks,
                                  row.list_row && row.marker ? std::optional<int>(row.marker->gap_center) : std::nullopt,
                                  row.preserve});
            }
            previous = &row;
        }
    }
    return result;
}

} // namespace

std::vector<TranslatedOcrBlock> translate_ocr_blocks(const OcrResult &recognition,
                                                     const RgbImage &source,
                                                     const std::vector<TextBaseline> &baselines,
                                                     std::string_view target_language,
                                                     const TranslationEngine &translator, std::size_t max_context_bytes,
                                                     TranslationRequestCounts *counts) {
    if (target_language.find_first_not_of(whitespace) == std::string_view::npos) {
        throw std::invalid_argument("target language must not be blank");
    }
    std::vector<TranslatedOcrBlock> result;
    auto regions = make_regions(recognition.text_lines, source, baselines);
    for (auto &region : regions) {
        std::vector<std::string> texts;
        std::vector<bool> preserved;
        texts.reserve(region.size());
        preserved.reserve(region.size());
        for (auto &block : region) {
            texts.push_back(std::move(block.text));
            preserved.push_back(block.preserve);
        }
        const TranslationContext context(std::move(texts), max_context_bytes, std::move(preserved));
        auto translations = translator.translate_region(context, target_language, counts);
        for (std::size_t index = 0; index < region.size(); ++index) {
            auto &block = region[index];
            result.push_back({block.line_index, std::move(block.fragments), context.fragment(index),
                              std::move(translations[index]), block.blank_lines_before, block.content_left,
                              block.preserve});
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
