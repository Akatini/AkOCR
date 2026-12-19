#include "ocr_application.h"

#include <algorithm>
#include <stdexcept>

#include "image/encoded_image.h"
#include "image/text_baseline.h"
#include "ocr_translation_layout.h"
#include "translation/text_policy.h"

namespace {

std::vector<TextBaseline> block_baselines(const TranslatedOcrBlock &block, const std::vector<TextBaseline> &baselines) {
    std::vector<TextBaseline> selected;
    std::size_t covered = 0;
    for (const auto &baseline : baselines) {
        const auto in_block = [&](const TextBaselineFragment &ref) {
            return std::any_of(block.fragments.begin(), block.fragments.end(), [&](const auto &candidate) {
                return candidate.line_index == ref.line_index && candidate.fragment_index == ref.fragment_index;
            });
        };
        if (!baseline.fragments.empty() && std::all_of(baseline.fragments.begin(), baseline.fragments.end(), in_block)) {
            selected.push_back(baseline);
            covered += baseline.fragments.size();
        }
    }
    if (covered != block.fragments.size()) {
        return {};
    }
    return selected;
}

} // namespace

ImageTranslationResult OcrApplication::translate_image(const std::filesystem::path &image_path,
                                                       std::string_view target_language,
                                                       const TranslationEngine &translator,
                                                       const ImageTextStyle &style,
                                                       std::size_t max_context_bytes) {
    if (target_language.find_first_not_of(" \t\r\n") == std::string_view::npos) {
        throw std::invalid_argument("target language must not be blank");
    }

    const auto source = load_rgb_image(image_path);
    const auto recognition = recognize_image(image_path);
    const auto baselines = estimate_text_baselines(source, recognition);
    ImageTranslationResult result{source, {}, 0, {}};
    const auto blocks = translate_ocr_blocks(recognition, source, baselines, target_language, translator, max_context_bytes,
                                             &result.translation_requests);
    result.text = format_translated_ocr_text(blocks);
    result.already_in_target_language = !blocks.empty() && std::all_of(blocks.begin(), blocks.end(),
        [&](const auto &block) { return translation_text::can_keep_original(block.original, target_language); });
    result.all_text_preserved = std::any_of(blocks.begin(), blocks.end(), [](const auto &block) { return block.preserved; }) &&
        std::all_of(blocks.begin(), blocks.end(), [&](const auto &block) {
            return block.preserved || translation_text::can_keep_original(block.original, target_language);
        });
    for (const auto &block : blocks) {
        if (block.translated == block.original) {
            continue;
        }
        try {
            const auto guides = block_baselines(block, baselines);
            image_editor_.replace_on_baselines(source, result.image, recognition, guides, block.translated,
                                               style, block.content_left);
            result.edited_lines += guides.size();
        } catch (const std::invalid_argument &error) {
            result.skipped.push_back({block.line_index, error.what()});
        } catch (const std::runtime_error &error) {
            result.skipped.push_back({block.line_index, error.what()});
        }
    }
    return result;
}
