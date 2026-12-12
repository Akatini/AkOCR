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

    std::string context;
    if (target_index > 0) {
        const auto &previous = fragments_[target_index - 1];
        if (previous.size() <= max_context_bytes_ && previous.find_first_not_of(" \t\r\n") != std::string::npos) {
            context = previous;
        }
    }

    if (target_index + 1 < fragments_.size()) {
        const auto &next = fragments_[target_index + 1];
        const std::size_t remaining = max_context_bytes_ - context.size();
        const std::size_t separator_size = context.empty() ? 0 : 1;
        if (remaining >= separator_size && next.size() <= remaining - separator_size &&
            next.find_first_not_of(" \t\r\n") != std::string::npos) {
            if (!context.empty()) {
                context += '\n';
            }
            context += next;
        }
    }
    return {fragments_[target_index], std::string(target_language), std::move(context)};
}
