#include "base64.h"

#include <windows.h>
#include <wincrypt.h>

#include <stdexcept>

namespace net {

std::string encode_base64(const std::vector<unsigned char> &bytes) {
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    const auto size = static_cast<DWORD>(bytes.size());
    DWORD length = 0;
    if (!CryptBinaryToStringA(bytes.data(), size, flags, nullptr, &length)) {
        throw std::runtime_error("cannot size image Base64");
    }
    std::string encoded(length, '\0');
    if (!CryptBinaryToStringA(bytes.data(), size, flags, encoded.data(), &length)) {
        throw std::runtime_error("cannot encode image as Base64");
    }
    encoded.resize(length);
    return encoded;
}

}
