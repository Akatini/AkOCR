#pragma once

#include <cstdint>
#include <string>

namespace net {

struct HttpsEndpoint {
    std::wstring host;
    std::uint16_t port;
    std::wstring path;
};

struct HttpResponse {
    unsigned long status;
    std::string body;
};

HttpsEndpoint parse_https_url(const std::string &url);
HttpResponse post_https(const HttpsEndpoint &endpoint, const std::string &headers,
                        std::string &payload, int timeout_ms);

}
