#pragma once

#include "backend.h"
#include "net/https.h"

#include <chrono>
#include <string_view>
#include <vector>

struct TencentTranslationConfig {
    std::string secret_id;
    std::string secret_key;
    int timeout_seconds = 30;
};

struct TencentTranslationProviderConfig {
    std::string host;
    std::string action;
    std::string api_version;
    std::string display_name;
};

class TencentTranslationBackend final : public TranslationBackend {
public:
    struct TextPart {
        std::string_view text;
        std::string_view separator;
    };

    TencentTranslationBackend(TencentTranslationConfig config, TencentTranslationProviderConfig provider);
    std::string translate(const TranslationRequest &request) const override;

    const net::HttpsEndpoint &endpoint() const noexcept { return endpoint_; }
    int timeout_ms() const noexcept { return config_.timeout_seconds * 1000; }
    std::string payload_for(std::string_view text, std::string_view target_language) const;
    std::string headers_for(std::string_view payload) const;
    static std::string response_text(unsigned long status, std::string_view body);
    static std::vector<TextPart> split_text(std::string_view text);
    static std::chrono::milliseconds reserve_request();

private:
    TencentTranslationConfig config_;
    TencentTranslationProviderConfig provider_;
    net::HttpsEndpoint endpoint_;
};
