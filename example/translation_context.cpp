#include "translation_context.h"

#include <stdexcept>

std::string TranslationContextSelector::select(const std::vector<std::string> &paragraph,
                                               std::size_t target_index) const {
    if (target_index >= paragraph.size()) {
        throw std::out_of_range("target fragment index is outside the paragraph");
    }

    std::string context;
    if (target_index > 0) {
        const auto &previous = paragraph[target_index - 1];
        if (previous.size() <= max_context_bytes_ && previous.find_first_not_of(" \t\r\n") != std::string::npos) {
            context = previous;
        }
    }

    if (target_index + 1 < paragraph.size()) {
        const auto &next = paragraph[target_index + 1];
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
    return context;
}
