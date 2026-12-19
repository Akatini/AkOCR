#include "context.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

TranslationContext::TranslationContext(std::vector<std::string> fragments, std::size_t max_context_bytes,
                                       std::vector<bool> preserved)
    : fragments_(std::move(fragments)), max_context_bytes_(max_context_bytes), preserved_(std::move(preserved)) {
    if (!preserved_.empty() && preserved_.size() != fragments_.size()) {
        throw std::invalid_argument("each preservation flag must match a source fragment");
    }
}

TranslationRequest TranslationContext::make_request(std::size_t target_index,
                                                     std::string_view target_language) const {
    if (target_index >= fragments_.size()) {
        throw std::out_of_range("target fragment index is outside the paragraph");
    }
    return {fragments_[target_index], std::string(target_language),
            select_context(target_index, target_index + 1, max_context_bytes_, false)};
}

std::string TranslationContext::group_context(std::size_t begin, std::size_t end, std::size_t max_bytes) const {
    if (begin >= end || end > fragments_.size()) {
        throw std::out_of_range("target group is outside the paragraph");
    }
    return select_context(begin, end, std::min(max_context_bytes_, max_bytes), true);
}

std::string TranslationContext::select_context(std::size_t begin, std::size_t end, std::size_t max_bytes,
                                               bool prioritize_previous) const {
    std::size_t used_bytes = 0;
    std::vector<std::string_view> before;
    std::vector<std::string_view> after;
    const auto select = [&](std::string_view text, std::vector<std::string_view> &side) {
        const std::size_t separator = used_bytes == 0 ? 0 : 1;
        const auto remaining = max_bytes - used_bytes;
        if (remaining >= separator && text.size() <= remaining - separator &&
            text.find_first_not_of(" \t\r\n") != std::string_view::npos) {
            side.push_back(text);
            used_bytes += text.size() + separator;
        }
    };

    std::size_t previous = begin;
    std::size_t next = end;
    while (used_bytes < max_bytes && (previous > 0 || next < fragments_.size())) {
        if (previous > 0) {
            select(fragments_[--previous], before);
        }
        if (next < fragments_.size() && (!prioritize_previous || previous == 0)) {
            select(fragments_[next++], after);
        }
    }

    std::string context;
    context.reserve(used_bytes);
    const auto append = [&context](std::string_view text) {
        if (!context.empty()) {
            context += '\n';
        }
        context += text;
    };
    for (auto it = before.rbegin(); it != before.rend(); ++it) {
        append(*it);
    }
    for (const auto text : after) {
        append(text);
    }
    return context;
}
