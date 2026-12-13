#include "port_argument.h"
#include "translation/context.h"
#include "translation/engine.h"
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
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        if (argc == 2 && std::wstring_view(argv[1]) == L"--test-context") {
            run_context_tests();
            return 0;
        }
        if (argc == 3 && std::wstring_view(argv[1]) == L"--test") {
            run_context_tests();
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
