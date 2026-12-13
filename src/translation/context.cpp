#include "context.h"

#include <stdexcept>
#include <utility>

TranslationContext::TranslationContext(std::vector<std::string> fragments, std::size_t max_context_bytes)
    : fragments_(std::move(fragments)), max_context_bytes_(max_context_bytes) {}

TranslationRequest TranslationContext::make_request(std::size_t target_index,
                                                     std::string_view target_language) const {
    if (target_index >= fragments_.size()) {
        throw std::out_of_range("target fragment index is outside the paragraph");
    }

    std::size_t used_bytes = 0;
    std::vector<std::string_view> before;
    std::vector<std::string_view> after;
    const auto select = [&](std::string_view text, std::vector<std::string_view> &side) {
        const std::size_t separator = used_bytes == 0 ? 0 : 1;
        const auto remaining = max_context_bytes_ - used_bytes;
        if (remaining >= separator && text.size() <= remaining - separator &&
            text.find_first_not_of(" \t\r\n") != std::string_view::npos) {
            side.push_back(text);
            used_bytes += text.size() + separator;
        }
    };

    std::size_t previous = target_index;
    std::size_t next = target_index + 1;
    while (used_bytes < max_context_bytes_ && (previous > 0 || next < fragments_.size())) {
        if (previous > 0) {
            select(fragments_[--previous], before);
        }
        if (next < fragments_.size()) {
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
    return {fragments_[target_index], std::string(target_language), std::move(context)};
}
