#include "port_argument.h"
#include "translation/batch_payload.h"
#include "translation/context.h"
#include "translation/engine.h"
#include "translation/text_policy.h"
#include "utf8_argument.h"

#include <charconv>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t default_context_bytes = 1024;

std::size_t parse_target_index(std::string_view argument) {
    std::size_t index = 0;
    const auto end = argument.data() + argument.size();
    const auto result = std::from_chars(argument.data(), end, index);
    if (result.ec != std::errc{} || result.ptr != end) {
        throw std::invalid_argument("target index must be a nonnegative integer");
    }
    return index;
}

void expect_translation(const TranslationEngine &translator, const TranslationRequest &request,
                        std::string_view label, std::string_view expected,
                        std::string_view alternative = {}) {
    const auto translation = translator.translate(request);
    if (translation != expected && (alternative.empty() || translation != alternative)) {
        throw std::runtime_error(std::string(label) + " failed: " + translation);
    }
    std::cout << "PASS " << label << ": " << translation << '\n';
}

void expect_context(const std::vector<std::string> &paragraph, std::size_t target, std::size_t budget,
                    std::string_view expected, const char *label) {
    const TranslationContext context(paragraph, budget);
    const auto request = context.make_request(target, "English");
    if (request.text != paragraph.at(target) || request.target_language != "English" ||
        request.context != expected) {
        throw std::runtime_error(std::string("context selection failed: ") + label);
    }
}

void run_context_tests() {
    const std::vector<std::string> paragraph{"remote", u8"前文", "target", u8"后文", "distant"};
    expect_context(paragraph, 2, 13, u8"前文\n后文", "both immediate neighbors in order");
    expect_context(paragraph, 0, 100, u8"前文\ntarget\n后文\ndistant", "first fragment");
    expect_context(paragraph, 4, 100, u8"remote\n前文\ntarget\n后文", "last fragment");
    expect_context({"target"}, 0, 100, "", "single fragment");
    expect_context(paragraph, 2, 12, u8"前文", "budget includes separator and prefers previous");
    expect_context(paragraph, 2, 5, "", "no partial UTF-8 fragment");
    expect_context(paragraph, 2, 0, "", "zero budget");
    expect_context({"long previous", "target", "next"}, 1, 4, "next", "previous exceeds budget");
    expect_context({"remote", " \t", "target", "next"}, 2, 100, "remote\nnext", "skip a blank neighbor");
    expect_context({"far", "up", "target", "down", "end"}, 2, 10, "up\ndown", "near after beats far before");
    expect_context({"far", "up", "target", "down", "end"}, 2, 11, "far\nup\ndown", "farther before wins a tie");
    expect_context({"far", "up", "target", "down", "end"}, 2, 15, "far\nup\ndown\nend", "expand both sides");
    expect_context({"target", "one", "two"}, 0, 7, "one\ntwo", "expand on the only available side");

    std::vector<std::string> source{"first", "second", "third"};
    const TranslationContext context(source, 100);
    source[1] = "edited";
    const auto middle = context.make_request(1, "English");
    const auto last = context.make_request(2, u8"简体中文");
    if (middle.text != "second" || middle.context != "first\nthird" ||
        last.text != "third" || last.target_language != u8"简体中文" || last.context != "first\nsecond") {
        throw std::runtime_error("context did not retain its original fragments across requests");
    }

    try {
        context.make_request(source.size(), "English");
    } catch (const std::out_of_range &) {
        std::cout << "PASS context selection tests\n";
        return;
    }
    throw std::runtime_error("context selection accepted an invalid target index");
}

void run_batch_tests() {
    const TranslationContext context({"far", "near", "first", "second", "after"}, 13);
    if (context.group_context(2, 4, 12) != "far\nnear" ||
        context.group_context(2, 4, 100) != "far\nnear" ||
        context.group_context(2, 4, 2) != "" ||
        context.group_context(0, 2, 100) != "first\nsecond") {
        throw std::runtime_error("group context included a requested block or selected the wrong neighbors");
    }
    const TranslationBatchRequest request{{
        {"Branch", true}, {u8"旧系统仅供查询。", false},
        {"Restart it only after the build passes.", true}, {"Keep the old account read-only.", true},
        {"Rollback", true}, {"Do not remove the release tags.", true},
        {"Keep all environment variables specified in README.md.", true}
    }, u8"简体中文", "Git deployment"};
    const auto results = translation_batch_output(u8R"({"items":[
        {"id":5,"text":"回滚"},{"id":3,"text":"构建通过后再重启。"},{"id":1,"text":"分支"},
        {"id":2,"text":"不要覆盖原文"},{"id":3,"text":"重复编号"},{"id":4,"text":"译文"},
        {"id":7,"text":"README.md"},{"id":-1,"text":"无效编号"},{"id":8,"text":"无效编号"}
    ]})", request);
    if (results.size() != 7 || results[0] != u8"分支" || results[1] || results[2] ||
        results[3] || results[4] != u8"回滚" || results[5] || results[6]) {
        throw std::runtime_error("group translation lost its source IDs or accepted an invalid result");
    }
    std::cout << "PASS group context and response validation\n";
}

void run_tests(const TranslationEngine &translator) {
    const auto chinese = translator.translate("A Git branch points to a commit.", u8"简体中文");
    if (chinese.find(u8"分支") == std::string::npos || chinese.find(u8"提交") == std::string::npos) {
        throw std::runtime_error("English to Chinese failed: " + chinese);
    }
    std::cout << "PASS English to Chinese: " << chinese << '\n';

    const auto english = translator.translate(u8"在 Windows 上，文件 API 使用 UTF-16 宽字符。", u8"英语");
    if (english.find("UTF-16") == std::string::npos || english.find("wide char") == std::string::npos) {
        throw std::runtime_error("Chinese to English failed: " + english);
    }
    std::cout << "PASS Chinese to English: " << english << '\n';

    expect_translation(translator,
                       {"Branch", u8"简体中文", "A Git repository view lists commits and pull requests."},
                       "Git context", u8"分支");
    expect_translation(translator,
                       {"Branch", u8"简体中文", "A bank website lists each local office's address and opening hours."},
                       "Banking context", u8"分行", u8"网点");

    const TranslationContext context({"This is a Git repository.", "Branch",
                                      "Click here to switch between branches and see their commits."},
                                     default_context_bytes);
    expect_translation(translator, context.make_request(1, u8"简体中文"),
                       "Automatic paragraph context", u8"分支");

    for (const auto source : {u8"请将 useGPU 设为 true，然后点击 Save Changes。",
                              u8"请将 useGPU 设为 true，然后点击 sAvE cHaNgEs。"}) {
        const auto mixed = translator.translate(source, u8"简体中文");
        if (mixed.find("useGPU") == std::string::npos || mixed.find("Save Changes") != std::string::npos ||
            mixed.find("sAvE cHaNgEs") != std::string::npos || mixed.find(u8"保存") == std::string::npos) {
            throw std::runtime_error("mixed-language label translation failed: " + mixed);
        }
        std::cout << "PASS mixed-language label: " << mixed << '\n';
    }
}

void run_text_policy_tests() {
    using namespace translation_text;
    const auto offline = TranslationEngine::local(1);
    constexpr auto chinese = u8"关闭应用前请保存 README.md。";
    expect_translation(offline, {chinese, u8"简体中文"}, "skip text already in target language", chinese);
    if (can_keep_original(u8"請開啟設定。", u8"简体中文") ||
        can_keep_original(u8"请打开设置。", u8"繁體中文") ||
        can_keep_original(u8"設定を開く。", u8"简体中文") ||
        can_keep_original("FILE", "English") ||
        can_keep_original(u8"请点 SAVE CHANGES。", u8"简体中文") ||
        can_keep_original(u8"请 cLiCk。", u8"简体中文") ||
        can_keep_original(u8"微笑 friends.SoIsay。", u8"简体中文")) {
        throw std::runtime_error("mixed or ambiguous text was incorrectly skipped");
    }

    const std::string input = "Open GitHub, README.md and https://example.org/Api/v2 in v2.4.1.";
    if (protected_terms(input) != "GitHub | README.md | https://example.org/Api/v2 | v2.4.1" ||
        restore_term_case(input, u8"打开 github 和 readme.md，访问 https://example.org/api/v2。") !=
            u8"打开 GitHub 和 README.md，访问 https://example.org/Api/v2。" ||
        restore_term_case("GitHub github", "GITHUB") != "GITHUB") {
        throw std::runtime_error("case-sensitive term preservation failed");
    }
    const std::string result = u8"点击 SAVE CHANGES，然后打开 README.md。";
    const auto phrases = untranslated_english_phrases(result, result, u8"简体中文");
    if (normalize_english_case(u8"请 sAvE cHaNgEs, 保留 useGPU。", u8"简体中文") !=
            u8"请 save changes, 保留 useGPU。" ||
        phrases.size() != 1 || phrases.front().lowercase_text != "save changes" ||
        phrases.front().start != result.find("SAVE CHANGES") ||
        !untranslated_english_phrases(u8"使用 Visual Studio。", u8"使用 Visual Studio。", u8"简体中文").empty() ||
        !untranslated_english_phrases(u8"请点 Save Changes。", "Click Save Changes.", u8"简体中文").empty()) {
        throw std::runtime_error("mixed-language phrase detection failed");
    }
    std::cout << "PASS mixed-language and case-preservation policy\n";
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"--test-context") {
            run_context_tests();
            run_batch_tests();
            run_text_policy_tests();
            return 0;
        }
        if (argc == 3 && std::wstring_view(argv[1]) == L"--test") {
            run_context_tests();
            run_batch_tests();
            run_text_policy_tests();
            const auto translator = TranslationEngine::local(parse_port(utf8_argument(argv[2])));
            run_tests(translator);
            return 0;
        }
        if (argc >= 6 && std::wstring_view(argv[1]) == L"--paragraph") {
            const auto translator = TranslationEngine::local(parse_port(utf8_argument(argv[2])));
            const auto target_index = parse_target_index(utf8_argument(argv[4]));
            std::vector<std::string> paragraph;
            for (int i = 5; i < argc; ++i) {
                paragraph.push_back(utf8_argument(argv[i]));
            }
            const TranslationContext context(std::move(paragraph), default_context_bytes);
            const auto request = context.make_request(target_index, utf8_argument(argv[3]));
            std::cout << translator.translate(request) << '\n';
            return 0;
        }
        if (argc == 4 || argc == 5) {
            const auto translator = TranslationEngine::local(parse_port(utf8_argument(argv[1])));
            const TranslationRequest request{utf8_argument(argv[3]), utf8_argument(argv[2]),
                                             argc == 5 ? utf8_argument(argv[4]) : std::string{}};
            std::cout << translator.translate(request) << '\n';
            return 0;
        }
        std::cerr << "Usage: local_translation_example PORT TARGET_LANGUAGE TEXT [CONTEXT]\n"
                  << "       local_translation_example --paragraph PORT TARGET_LANGUAGE INDEX FRAGMENT...\n"
                  << "       local_translation_example --test PORT\n"
                  << "       local_translation_example --test-context\n";
        return 2;
    } catch (const std::exception &error) {
        std::cerr << "Local translation error: " << error.what() << '\n';
        return 1;
    }
}
