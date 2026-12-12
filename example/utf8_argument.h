#pragma once

#include <windows.h>

#include <stdexcept>
#include <string>

inline std::string utf8_argument(const wchar_t *argument) {
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, nullptr, 0, nullptr, nullptr);
    if (bytes == 0) {
        throw std::invalid_argument("invalid Unicode command-line argument");
    }
    std::string result(bytes, '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argument, -1, result.data(), bytes, nullptr, nullptr) != bytes) {
        throw std::invalid_argument("cannot convert command-line argument to UTF-8");
    }
    result.pop_back();
    return result;
}
