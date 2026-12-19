#pragma once

#include "backend.h"

std::string translation_batch_input(const TranslationBatchRequest &request);
std::vector<std::optional<std::string>> translation_batch_output(std::string_view response,
                                                                 const TranslationBatchRequest &request);
