#include "local_translation.h"
#include "utf8_argument.h"

#include <charconv>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

std::uint16_t parse_port(std::string_view argument) {
    unsigned int port = 0;
    const auto end = argument.data() + argument.size();
    const auto result = std::from_chars(argument.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end || port == 0 ||
        port > (std::numeric_limits<std::uint16_t>::max)()) {
        throw std::invalid_argument("port must be an integer from 1 to 65535");
    }
    return static_cast<std::uint16_t>(port);
}

void run_tests(const LocalTranslator &translator) {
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
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        if (argc == 3 && std::wstring_view(argv[1]) == L"--test") {
            const LocalTranslator translator(parse_port(utf8_argument(argv[2])));
            run_tests(translator);
            return 0;
        }
        if (argc == 4) {
            const LocalTranslator translator(parse_port(utf8_argument(argv[1])));
            std::cout << translator.translate(utf8_argument(argv[3]), utf8_argument(argv[2])) << '\n';
            return 0;
        }
        std::cerr << "Usage: local_translation_example PORT TARGET_LANGUAGE TEXT\n"
                  << "       local_translation_example --test PORT\n";
        return 2;
    } catch (const std::exception &error) {
        std::cerr << "Local translation error: " << error.what() << '\n';
        return 1;
    }
}
