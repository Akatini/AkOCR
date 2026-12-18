#pragma once

#include <optional>
#include <string>

enum class ModelProtocol { openai, anthropic };

struct ModelApiConfig {
    std::string api_key;
    int timeout_seconds = 30;
};

struct ModelApiProviderConfig {
    std::string base_url;
    std::string model;
    std::optional<double> temperature;
    std::optional<int> max_tokens;
    std::optional<bool> thinking;
    std::string display_name;
    ModelProtocol protocol = ModelProtocol::openai;
};
