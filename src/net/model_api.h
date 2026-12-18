#pragma once

#include "config/model_api_config.h"
#include "https.h"

#include <string_view>

namespace net {

struct ModelResponse {
    std::string text;
    std::string request_id;
};

class ModelApi {
public:
    ModelApi(const ModelApiConfig &config, const ModelApiProviderConfig &provider);

    std::string text_payload(std::string_view instruction, std::string_view text) const;
    std::string image_payload(std::string_view instruction, std::string_view mime, std::string_view base64) const;
    ModelResponse complete(std::string payload) const;
    static ModelResponse parse_response(ModelProtocol protocol, unsigned long status, std::string_view body);

    const HttpsEndpoint &endpoint() const noexcept { return endpoint_; }
    const std::string &headers() const noexcept { return headers_; }
    int timeout_ms() const noexcept { return timeout_ms_; }

private:
    ModelApiProviderConfig provider_;
    HttpsEndpoint endpoint_;
    std::string headers_;
    int timeout_ms_;
};

} // namespace net
