#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "engine.h"

class TranslationContext {
public:
    // Owns the source fragments of one paragraph or region, in reading order.
    explicit TranslationContext(std::vector<std::string> fragments, std::size_t max_context_bytes);

    // Chooses whole fragments outward from the zero-based index, earlier first at each distance.
    // The UTF-8 byte budget includes line breaks. Invalid indices throw std::out_of_range.
    TranslationRequest make_request(std::size_t target_index, std::string_view target_language) const;

private:
    std::vector<std::string> fragments_;
    std::size_t max_context_bytes_;
};
