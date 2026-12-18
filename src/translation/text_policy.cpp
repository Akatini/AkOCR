#include "text_policy.h"

#include <windows.h>

#include <algorithm>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace translation_text {
namespace {

bool ascii_lower(char ch) {
    return ch >= 'a' && ch <= 'z';
}

bool ascii_upper(char ch) {
    return ch >= 'A' && ch <= 'Z';
}

bool ascii_letter(char ch) {
    return ascii_lower(ch) || ascii_upper(ch);
}

bool digit(char ch) {
    return ch >= '0' && ch <= '9';
}

bool han_character(wchar_t ch) {
    return (ch >= 0x3400 && ch <= 0x4dbf) || (ch >= 0x4e00 && ch <= 0x9fff) || (ch >= 0xf900 && ch <= 0xfaff);
}

std::string folded_case(std::string_view term) {
    std::string folded(term);
    for (char &ch : folded) {
        if (ascii_upper(ch)) {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return folded;
}

struct Token {
    std::size_t start;
    std::string_view value;
};

bool token_character(char ch) {
    constexpr std::string_view symbols = "._-:/\\@%+~?&#=$";
    return ascii_letter(ch) || digit(ch) || symbols.find(ch) != std::string_view::npos;
}

std::vector<Token> tokens_in(std::string_view text) {
    std::vector<Token> tokens;
    for (std::size_t end = 0; end < text.size();) {
        const auto start = end;
        while (end < text.size() && token_character(text[end])) {
            ++end;
        }
        if (start == end) {
            ++end;
            continue;
        }
        auto value = text.substr(start, end - start);
        while (!value.empty() && (value.back() == '.' || value.back() == ':' || value.back() == '?')) {
            value.remove_suffix(1);
        }
        if (!value.empty()) {
            tokens.push_back({start, value});
        }
    }
    return tokens;
}

bool technical_term(std::string_view token) {
    if (token.find("://") != std::string_view::npos || token.find('\\') != std::string_view::npos ||
        token.find('_') != std::string_view::npos || token.find('@') != std::string_view::npos ||
        (token.substr(0, 2) == "--" && token.size() > 2 && ascii_letter(token[2]))) {
        return true;
    }
    const auto dash = token.find('-');
    if (dash != std::string_view::npos && dash > 0 && dash + 1 < token.size() &&
        std::all_of(token.begin(), token.begin() + dash, ascii_upper) &&
        std::all_of(token.begin() + dash + 1, token.end(), digit)) {
        return true;
    }
    const auto dot = token.find_last_of('.');
    if (dot != std::string_view::npos && dot > 0 && dot + 1 < token.size()) {
        const auto suffix = token.substr(dot + 1);
        // File extensions, domain suffixes, decimals and version components are kept verbatim.
        const auto extension_case = std::any_of(suffix.begin(), suffix.end(), ascii_upper) ? ascii_upper : ascii_lower;
        return suffix.size() <= 6 && std::all_of(suffix.begin(), suffix.end(), [&](char ch) {
            return extension_case(ch) || digit(ch);
        }) && std::any_of(token.begin(), token.begin() + dot, [](char ch) { return ascii_letter(ch) || digit(ch); });
    }
    // A capital letter after a lowercase one is common in product names and code identifiers.
    const auto transition = std::adjacent_find(token.begin(), token.end(), [](char left, char right) {
        return ascii_lower(left) && ascii_upper(right);
    });
    if (token.size() < 4 || transition == token.end()) {
        return false;
    }
    const auto capital = transition + 1;
    // Require a conventional capitalized component or an acronym suffix.
    return (token.end() - capital >= 3 && std::all_of(capital + 1, token.end(), ascii_lower)) ||
           (token.end() - capital >= 2 && std::all_of(capital, token.end(), ascii_upper));
}

std::wstring without_technical_terms(std::string_view text) {
    if (text.empty() || text.size() > (std::numeric_limits<int>::max)()) {
        return {};
    }
    std::string plain(text);
    for (const auto &token : tokens_in(text)) {
        if (technical_term(token.value)) {
            plain.replace(token.start, token.value.size(), token.value.size(), ' ');
        }
    }
    const auto bytes = static_cast<int>(plain.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, plain.data(), bytes, nullptr, 0);
    if (length == 0) {
        return {};
    }
    std::wstring wide(length, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, plain.data(), bytes, wide.data(), length)) {
        return {};
    }
    return wide;
}

Script classify(std::wstring_view text) {
    unsigned han = 0;
    unsigned latin = 0;
    for (const wchar_t ch : text) {
        if (han_character(ch)) {
            ++han;
        } else if (ch <= 0x7f && ascii_letter(static_cast<char>(ch))) {
            ++latin;
        } else {
            WORD type = 0;
            if (ch == 0xfffd || (ch >= 0xd800 && ch <= 0xdfff) ||
                !GetStringTypeW(CT_CTYPE1, &ch, 1, &type) || (type & C1_ALPHA)) {
                return Script::other;
            }
        }
    }
    if (han >= 2 && latin == 0) {
        return Script::han;
    }
    return han == 0 && latin >= 3 ? Script::latin : Script::other;
}

DWORD chinese_conversion(std::string_view target) {
    const auto language = folded_case(target);
    if (language == u8"简体中文" || language == "zh-cn" || language == "zh-hans" || language == "simplified chinese") {
        return LCMAP_SIMPLIFIED_CHINESE;
    }
    if (language == u8"繁體中文" || language == u8"繁体中文" || language == "zh-tw" ||
        language == "zh-hant" || language == "traditional chinese") {
        return LCMAP_TRADITIONAL_CHINESE;
    }
    return 0;
}

bool ordinary_english_word(std::string_view word) {
    if (word.size() < 3 || technical_term(word) ||
        !std::all_of(word.begin(), word.end(), ascii_letter)) {
        return false;
    }
    const auto lower = folded_case(word);
    constexpr std::string_view vowels = "aeiouy";
    const auto vowel_count = std::count_if(lower.begin(), lower.end(), [&](char ch) {
        return vowels.find(ch) != std::string_view::npos;
    });
    return vowel_count != 0 && (word.size() > 3 || vowel_count > 1 || lower == word);
}

bool title_case_word(std::string_view word) {
    return word.size() >= 3 && ascii_upper(word.front()) && std::all_of(word.begin() + 1, word.end(), ascii_lower);
}

bool follows_ui_action(std::string_view prefix) {
    const auto end = prefix.find_last_not_of(" \t");
    if (end == std::string_view::npos) {
        return false;
    }
    prefix = prefix.substr(0, end + 1);
    for (const std::string_view action : {u8"点击", u8"點擊", u8"选择", u8"選擇", u8"按下", u8"点", u8"點"}) {
        if (prefix.size() >= action.size() && prefix.substr(prefix.size() - action.size()) == action) {
            return true;
        }
    }
    return false;
}

} // namespace

Script script(std::string_view text) {
    return classify(without_technical_terms(text));
}

bool mixes_han_and_latin(std::string_view text) {
    const auto wide = without_technical_terms(text);
    return std::any_of(wide.begin(), wide.end(), han_character) &&
           std::any_of(wide.begin(), wide.end(), [](wchar_t ch) {
               return ch <= 0x7f && ascii_letter(static_cast<char>(ch));
           });
}

bool can_keep_original(std::string_view text, std::string_view target_language) {
    const auto conversion = chinese_conversion(target_language);
    if (!conversion) {
        // A Latin-script word could belong to many target languages.
        return false;
    }
    const auto wide = without_technical_terms(text);
    if (classify(wide) != Script::han) {
        return false;
    }
    const auto length = static_cast<int>(wide.size());
    std::wstring converted(length, L'\0');
    return LCMapStringEx(LOCALE_NAME_INVARIANT, conversion, wide.data(), length,
                         converted.data(), length, nullptr, nullptr, 0) == length && converted == wide;
}

std::string protected_terms(std::string_view text) {
    std::vector<std::string_view> unique;
    std::string list;
    for (const auto &token : tokens_in(text)) {
        if (technical_term(token.value) && std::find(unique.begin(), unique.end(), token.value) == unique.end()) {
            if (!list.empty()) {
                list += " | ";
            }
            list += token.value;
            unique.push_back(token.value);
        }
    }
    return list;
}

std::string normalize_english_case(std::string_view text, std::string_view target_language) {
    std::string result(text);
    if (!chinese_conversion(target_language)) {
        return result;
    }
    for (const auto &token : tokens_in(text)) {
        const auto word = token.value;
        if (ordinary_english_word(word) && std::any_of(word.begin(), word.end(), ascii_lower) &&
            std::any_of(word.begin() + 1, word.end(), ascii_upper)) {
            result.replace(token.start, word.size(), folded_case(word));
        }
    }
    return result;
}

std::string restore_term_case(std::string_view source, std::string translated) {
    std::map<std::string, std::string_view> originals;
    bool has_terms = false;
    for (const auto &token : tokens_in(source)) {
        has_terms |= technical_term(token.value);
        const auto [entry, inserted] = originals.emplace(folded_case(token.value), token.value);
        if (!inserted && entry->second != token.value) {
            entry->second = {};
        }
    }
    if (!has_terms) {
        return translated;
    }
    for (const auto &token : tokens_in(translated)) {
        const auto found = originals.find(folded_case(token.value));
        if (found != originals.end() && technical_term(found->second) && found->second != token.value) {
            std::copy(found->second.begin(), found->second.end(), translated.begin() + token.start);
        }
    }
    return translated;
}

std::vector<EnglishPhrase> untranslated_english_phrases(std::string_view source, std::string_view translation,
                                                        std::string_view target_language) {
    std::vector<EnglishPhrase> phrases;
    if (!chinese_conversion(target_language) || !mixes_han_and_latin(source)) {
        return phrases;
    }
    if (!mixes_han_and_latin(translation)) {
        return phrases;
    }
    const auto folded_source = folded_case(source);
    const auto tokens = tokens_in(translation);
    for (std::size_t index = 0; index < tokens.size();) {
        if (!ordinary_english_word(tokens[index].value)) {
            ++index;
            continue;
        }
        const auto first = index++;
        while (index < tokens.size()) {
            const auto end = tokens[index - 1].start + tokens[index - 1].value.size();
            const auto gap = translation.substr(end, tokens[index].start - end);
            if (gap.find_first_not_of(" \t") != std::string_view::npos ||
                !ordinary_english_word(tokens[index].value)) {
                break;
            }
            ++index;
        }
        if (index - first >= 2) {
            const auto start = tokens[first].start;
            const bool possible_name = std::all_of(tokens.begin() + first, tokens.begin() + index,
                [](const Token &token) { return title_case_word(token.value); });
            if (possible_name && !follows_ui_action(translation.substr(0, start))) {
                continue;
            }
            const auto end = tokens[index - 1].start + tokens[index - 1].value.size();
            const auto text = translation.substr(start, end - start);
            auto letters = folded_case(text);
            const auto match = folded_source.find(letters);
            if (match != std::string::npos &&
                (match == 0 || !ascii_letter(folded_source[match - 1])) &&
                (match + letters.size() == folded_source.size() || !ascii_letter(folded_source[match + letters.size()]))) {
                phrases.push_back({start, std::move(letters)});
            }
        }
    }
    return phrases;
}

} // namespace translation_text
