#include "ocr_backend.h"

#include <chrono>
#include <utility>

#include "image/encoded_image.h"

namespace {

constexpr char instruction[] =
    u8"按从上到下的阅读顺序转写图片中可见的文字。图中每一行对应输出的一行，保留段落间的空行。"
    u8"逐字保留标点、大小写和代码标识。直接输出纯文本，避免添加 Markdown 格式或解释。"
    u8"没有可见文字时输出空文本。";

}

MultimodalOcrBackend::MultimodalOcrBackend(const MultimodalOcrConfig &config,
                                         const MultimodalOcrProviderConfig &provider)
    : client_(config, provider) {}

OcrResult MultimodalOcrBackend::recognize(const std::filesystem::path &image_path, OcrTimings *timings) {
    const auto image = load_encoded_image(image_path, ChatCompletionsClient::max_image_bytes);
    using Clock = std::chrono::steady_clock;
    const auto start = timings ? Clock::now() : Clock::time_point{};
    auto response = client_.complete(instruction, image.bytes);
    if (timings) {
        timings->remote_request.elapsed = Clock::now() - start;
        timings->remote_request.calls = 1;
    }

    OcrResult result;
    result.page.image_width = image.width;
    result.page.image_height = image.height;
    result.text = std::move(response.text);
    result.request_id = std::move(response.request_id);
    return result;
}
