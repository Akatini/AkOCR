#include "engine.h"

#include "context.h"
#include "local_backend.h"
#include "model_backend.h"
#include "text_policy.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

TranslationEngine::TranslationEngine(std::unique_ptr<TranslationBackend> backend, std::size_t batch_budget) noexcept
    : backend_(std::move(backend)), batch_budget_(batch_budget) {}

TranslationEngine::~TranslationEngine() = default;

TranslationEngine TranslationEngine::local(std::uint16_t port, TranslationBatchMode mode) {
    if (port == 0) {
        throw std::invalid_argument("llama-server port must be nonzero");
    }
    return TranslationEngine(std::make_unique<LocalTranslationBackend>(port),
                             mode == TranslationBatchMode::grouped ? 1000 : 0);
}

TranslationEngine TranslationEngine::language_model(const ModelApiConfig &config, const ModelApiProviderConfig &provider,
                                                     TranslationBatchMode mode) {
    const auto output_budget = provider.max_tokens.value_or(1024);
    const auto budget = output_budget < 1024 ? 0 : (output_budget < 2048 ? 1200 : 2400);
    return TranslationEngine(std::make_unique<ModelTranslationBackend>(config, provider),
                             mode == TranslationBatchMode::sequential ? 0 : budget);
}

std::string TranslationEngine::translate(const TranslationRequest &request) const {
    if (request.text.find_first_not_of(" \t\r\n") == std::string::npos ||
        request.target_language.find_first_not_of(" \t\r\n") == std::string::npos) {
        throw std::invalid_argument("text and target language must not be blank");
    }
    if (translation_text::can_keep_original(request.text, request.target_language)) {
        return request.text;
    }
    return translation_text::restore_term_case(request.text, backend_->translate(request));
}

std::string TranslationEngine::translate(std::string_view text, std::string_view target_language) const {
    return translate({std::string(text), std::string(target_language)});
}

std::vector<std::string> TranslationEngine::translate_region(const TranslationContext &context,
                                                             std::string_view target_language,
                                                             TranslationRequestCounts *counts) const {
    constexpr std::string_view whitespace = " \t\r\n";
    if (target_language.find_first_not_of(whitespace) == std::string_view::npos) {
        throw std::invalid_argument("target language must not be blank");
    }
    std::vector<std::string> results(context.size());
    std::vector<bool> needs_translation;
    needs_translation.reserve(context.size());
    for (std::size_t index = 0; index < context.size(); ++index) {
        const auto &text = context.fragment(index);
        const bool translate = !context.preserves(index) && text.find_first_not_of(whitespace) != std::string::npos &&
                               !translation_text::can_keep_original(text, target_language);
        needs_translation.push_back(translate);
        if (!translate) {
            results[index] = text;
        }
    }

    auto budget = batch_budget_;
    for (std::size_t begin = 0; begin < context.size();) {
        if (!needs_translation[begin]) {
            ++begin;
            continue;
        }
        std::size_t end = begin;
        std::size_t remaining = budget;
        std::size_t requested = 0;
        TranslationBatchRequest group{{}, target_language, {}};
        constexpr std::size_t max_items = 8;
        constexpr std::size_t bytes_per_item = 64;
        while (end < context.size() && group.items.size() < max_items && remaining >= bytes_per_item &&
               context.fragment(end).size() <= (remaining - bytes_per_item) / 2) {
            const auto &text = context.fragment(end);
            group.items.push_back({text, needs_translation[end]});
            remaining -= 2 * text.size() + bytes_per_item;
            requested += needs_translation[end];
            ++end;
        }
        const bool grouped = requested >= 2;
        if (grouped) {
            group.context = context.group_context(begin, end, remaining);
            if (counts) {
                ++counts->groups;
            }
            try {
                auto batch = backend_->translate_batch(group);
                const auto count = std::min(batch.size(), group.items.size());
                for (std::size_t offset = 0; offset < count; ++offset) {
                    if (group.items[offset].translate && batch[offset]) {
                        auto &result = results[begin + offset];
                        result = translation_text::restore_term_case(context.fragment(begin + offset),
                                                                     std::move(*batch[offset]));
                    }
                }
            } catch (const std::runtime_error &) {
                // Let the single-block request report a service failure if it also fails.
                budget = 0;
            }
        } else {
            end = begin + 1;
        }
        for (auto index = begin; index < end; ++index) {
            if (needs_translation[index] && results[index].empty()) {
                if (counts) {
                    ++counts->single_blocks;
                    counts->fallback_blocks += grouped;
                }
                results[index] = translate(context.make_request(index, target_language));
            }
        }
        begin = end;
    }
    return results;
}
