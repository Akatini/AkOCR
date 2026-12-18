#pragma once

#include <string>
#include <string_view>

namespace tencent_tc3 {

struct Request {
    const std::string &secret_id;
    const std::string &secret_key;
    const std::string &host;
    const std::string &action;
    const std::string &version;
    const std::string &service;
    std::string_view region;
};

std::string ascii_lower(std::string value);
std::string headers_for(const Request &request, std::string_view payload);

} // namespace tencent_tc3
