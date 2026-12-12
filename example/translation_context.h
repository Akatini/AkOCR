#pragma once

#include <cstddef>
#include <string>
#include <vector>

class TranslationContextSelector {
public:
    explicit TranslationContextSelector(std::size_t max_context_bytes) noexcept
        : max_context_bytes_(max_context_bytes) {}

    // Returns the immediate neighbors in reading order, within the UTF-8 byte budget.
    std::string select(const std::vector<std::string> &paragraph, std::size_t target_index) const;

private:
    std::size_t max_context_bytes_;
};
