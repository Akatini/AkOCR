#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "engine.h"

class TranslationContext {
public:
    // Owns the source fragments of one paragraph or region, in reading order.
    explicit TranslationContext(std::vector<std::string> fragments, std::size_t max_context_bytes,
                                std::vector<bool> preserved = {});

    // Chooses whole fragments outward from the zero-based index, earlier first at each distance.
    // The UTF-8 byte budget includes line breaks. Invalid indices throw std::out_of_range.
    TranslationRequest make_request(std::size_t target_index, std::string_view target_language) const;

    std::size_t size() const noexcept { return fragments_.size(); }
    const std::string &fragment(std::size_t index) const { return fragments_.at(index); }
    bool preserves(std::size_t index) const { return !preserved_.empty() && preserved_.at(index); }
    std::string group_context(std::size_t begin, std::size_t end, std::size_t max_bytes) const;

private:
    std::string select_context(std::size_t begin, std::size_t end, std::size_t max_bytes,
                               bool prioritize_previous) const;

    std::vector<std::string> fragments_;
    std::size_t max_context_bytes_;
    std::vector<bool> preserved_;
};
