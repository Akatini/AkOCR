#pragma once

#include <string>
#include <vector>

namespace net {

std::string encode_base64(const std::vector<unsigned char> &bytes);

}
