#include "batch_payload.h"

#include "text_policy.h"

#include <cstdint>
#include <utility>

#include <nlohmann/json.hpp>

std::string translation_batch_input(const TranslationBatchRequest &request) {
    using Json = nlohmann::json;
    auto items = Json::array();
    for (std::size_t index = 0; index < request.items.size(); ++index) {
        const auto &item = request.items[index];
        Json entry{{"id", index + 1}, {"translate", item.translate},
                   {"text", item.translate ? translation_text::normalize_english_case(item.text, request.target_language)
                                           : std::string(item.text)}};
        if (item.translate) {
            if (const auto terms = translation_text::protected_terms(item.text); !terms.empty()) {
                entry["protected_terms"] = terms;
            }
        }
        items.push_back(std::move(entry));
    }
    return Json{{"target_language", request.target_language}, {"items", std::move(items)},
                {"context", request.context}}.dump();
}

std::vector<std::optional<std::string>> translation_batch_output(std::string_view response,
                                                                 const TranslationBatchRequest &request) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = response.find_first_not_of(whitespace);
    const auto last = response.find_last_not_of(whitespace);
    if (first != std::string_view::npos) {
        response = response.substr(first, last - first + 1);
        if (response.size() >= 6 && response.substr(0, 3) == "```" &&
            response.substr(response.size() - 3) == "```") {
            const auto newline = response.find('\n');
            if (newline != std::string_view::npos && newline < response.size() - 3) {
                response = response.substr(newline + 1, response.size() - newline - 4);
            }
        }
    }
    std::vector<std::optional<std::string>> results(request.items.size());
    const auto body = nlohmann::json::parse(response, nullptr, false);
    if (!body.is_object() || !body.contains("items") || !body["items"].is_array()) {
        return results;
    }
    std::vector<bool> seen(results.size());
    for (const auto &entry : body["items"]) {
        const auto id_field = entry.find("id");
        if (id_field == entry.end() || !id_field->is_number_integer()) {
            continue;
        }
        const auto id = id_field->get<std::uint64_t>();
        if (id == 0 || id > results.size() || !request.items[id - 1].translate) {
            continue;
        }
        const auto index = static_cast<std::size_t>(id - 1);
        if (seen[index]) {
            results[index].reset();
            continue;
        }
        seen[index] = true;
        const auto text = entry.find("text");
        if (text != entry.end() && text->is_string()) {
            const auto &value = text->get_ref<const std::string &>();
            const auto start = value.find_first_not_of(whitespace);
            if (start == std::string::npos) {
                continue;
            }
            const auto trimmed = std::string_view(value).substr(start, value.find_last_not_of(whitespace) - start + 1);
            const auto source = request.items[index].text;
            if (source.size() > trimmed.size() + 24 &&
                (trimmed == u8"译文" || trimmed == "translation" ||
                 translation_text::protected_terms(trimmed) == trimmed)) {
                continue;
            }
            if (translation_text::untranslated_english_phrases(source, value, request.target_language).empty()) {
                results[index] = value;
            }
        }
    }
    return results;
}
