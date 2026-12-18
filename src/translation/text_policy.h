#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace translation_text {

enum class Script { other, han, latin };

Script script(std::string_view text);
bool can_keep_original(std::string_view text, std::string_view target_language);
std::string protected_terms(std::string_view text);
std::string normalize_english_case(std::string_view text, std::string_view target_language);
std::string restore_term_case(std::string_view source, std::string translated);
bool mixes_han_and_latin(std::string_view text);

struct EnglishPhrase {
    std::size_t start;
    std::string lowercase_text;
};

std::vector<EnglishPhrase> untranslated_english_phrases(std::string_view source, std::string_view translation,
                                                        std::string_view target_language);

} // namespace translation_text
