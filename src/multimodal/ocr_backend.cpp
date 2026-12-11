#include "ocr_backend.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#include <utility>

#include <nlohmann/json.hpp>

#include "contact_sheet.h"
#include "det/det.h"
#include "image/encoded_image.h"
#include "stb/stb_image.h"

namespace {

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

constexpr std::size_t max_boxes_per_request = 8;
constexpr char whole_image_instruction[] =
    u8"按阅读顺序逐行转写图片中可见的文字，同一高度的不同栏单独输出，保留大小写、标点和代码标识。"
    u8"只输出 JSON 对象 {\"lines\":[{\"text\":\"原文\",\"bbox\":[left,top,right,bottom]}]}。"
    u8"坐标使用原图像素整数，左上角为原点，框紧贴对应文字。位置无法判断时用 null。"
    u8"可用空文本行表示段落间的空行。没有可见文字时返回空数组。原图尺寸为 ";

constexpr char contact_sheet_instruction[] =
    u8"你是 OCR 转写器。图片由多个卡片组成，每张卡片上方印有 ID，只读该 ID 下方裁图中的文字。"
    u8"保留原文字母大小写、标点和数字。不要推测被裁掉的文字。"
    u8"只输出 JSON 对象 {\"items\":[{\"id\":1,\"text\":\"原文\"}]}。"
    u8"每个指定 ID 恰好一项，id 是整数。卡片编号、图标和装饰图形不属于原文，没有文字的项返回空字符串。"
    u8"本次要求的完整 ID 列表是 ";

std::optional<OcrGeometry> estimate_geometry(const Json &item, int width, int height) {
    const auto bbox = item.find("bbox");
    if (bbox == item.end() || !bbox->is_array() || bbox->size() != 4) {
        return std::nullopt;
    }
    std::array<int, 4> bounds{};
    for (std::size_t i = 0; i < bounds.size(); ++i) {
        const auto &coordinate = (*bbox)[i];
        if (!coordinate.is_number_integer()) {
            return std::nullopt;
        }
        const auto value = coordinate.get<double>();
        if (value < 0 || value > (i % 2 == 0 ? width : height)) {
            return std::nullopt;
        }
        bounds[i] = static_cast<int>(value);
    }
    if (bounds[0] >= bounds[2] || bounds[1] >= bounds[3]) {
        return std::nullopt;
    }
    return OcrGeometry{{bounds[0], bounds[1], bounds[2], bounds[3]}, {}, OcrGeometrySource::multimodal_estimate};
}

ChatCompletionsResponse request(const ChatCompletionsClient &client, std::string_view instruction,
                                const std::vector<unsigned char> &image, OcrResult &result, OcrTimings *timings) {
    const auto start = timings ? Clock::now() : Clock::time_point{};
    auto response = client.complete(instruction, image);
    if (timings) {
        timings->remote_request.elapsed += Clock::now() - start;
        ++timings->remote_request.calls;
    }
    if (!response.request_id.empty()) {
        if (result.request_ids.empty()) {
            result.request_id = response.request_id;
        }
        result.request_ids.push_back(response.request_id);
    }
    return response;
}

std::string list_ids(const std::vector<NumberedTextBox> &boxes) {
    std::string ids;
    for (const auto &box : boxes) {
        if (!ids.empty()) {
            ids += ", ";
        }
        ids += std::to_string(box.id);
    }
    return ids;
}

std::vector<NumberedTextBox> recognize_batch(const ChatCompletionsClient &client, const unsigned char *rgb,
                                            OcrResult &result, const std::vector<NumberedTextBox> &boxes,
                                            std::vector<std::optional<std::string>> &texts, OcrTimings *timings) {
    const auto png = make_contact_sheet(rgb, result.page.image_width, boxes);
    const auto instruction = contact_sheet_instruction + list_ids(boxes) + ".";
    const auto response = request(client, instruction, png, result, timings);
    const auto body = Json::parse(response.text, nullptr, false);
    if (!body.is_object() || !body.contains("items") || !body["items"].is_array()) {
        return boxes;
    }

    std::vector<std::size_t> appearances(boxes.size());
    std::vector<std::optional<std::string>> recognized(boxes.size());
    for (const auto &item : body["items"]) {
        if (!item.is_object() || !item.contains("id") || !item["id"].is_number_integer()) {
            continue;
        }
        const auto id = item["id"].get<std::uint64_t>();
        const auto expected = std::find_if(boxes.begin(), boxes.end(), [id](const NumberedTextBox &box) {
            return box.id == id;
        });
        if (expected == boxes.end()) {
            continue;
        }
        const auto index = static_cast<std::size_t>(expected - boxes.begin());
        ++appearances[index];
        if (item.contains("text") && item["text"].is_string()) {
            recognized[index] = item["text"].get<std::string>();
        }
    }
    std::vector<NumberedTextBox> unresolved;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        if (appearances[i] == 1 && recognized[i]) {
            texts[boxes[i].id - 1] = std::move(recognized[i]);
        } else {
            unresolved.push_back(boxes[i]);
        }
    }
    return unresolved;
}

}

struct MultimodalOcrBackend::Detection {
    explicit Detection(const std::filesystem::path &model)
        : detector(env, model.c_str(), Ort::SessionOptions{}) {}

    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "ak_ocr_det"};
    TextDetector detector;
};

MultimodalOcrBackend::MultimodalOcrBackend(const MultimodalOcrConfig &config,
                                         const MultimodalOcrProviderConfig &provider)
    : client_(config, provider) {}

MultimodalOcrBackend::MultimodalOcrBackend(const MultimodalOcrConfig &config,
                                         const MultimodalOcrProviderConfig &provider,
                                         const std::filesystem::path &detector_model)
    : client_(config, provider), detection_(std::make_unique<Detection>(detector_model)) {}

MultimodalOcrBackend::~MultimodalOcrBackend() = default;

OcrResult MultimodalOcrBackend::recognize(const std::filesystem::path &image_path, OcrTimings *timings) {
    if (detection_) {
        return recognize_with_detector(image_path, timings);
    }
    const auto image = load_encoded_image(image_path, ChatCompletionsClient::max_image_bytes);
    OcrResult result;
    result.page.image_width = image.width;
    result.page.image_height = image.height;
    const auto instruction = whole_image_instruction + std::to_string(image.width) + " x " +
                             std::to_string(image.height) + ".";
    const auto response = request(client_, instruction, image.bytes, result, timings);
    try {
        const auto body = Json::parse(response.text);
        for (const auto &item : body.at("lines").get_ref<const Json::array_t &>()) {
            auto text = item.at("text").get<std::string>();
            OcrTextLine line{text, {}};
            if (!text.empty()) {
                line.fragments.push_back({std::move(text), estimate_geometry(item, image.width, image.height), {}, {}});
            }
            result.text_lines.push_back(std::move(line));
        }
    } catch (const Json::exception &) {
        throw std::runtime_error("invalid multimodal OCR layout response");
    }
    return result;
}

OcrResult MultimodalOcrBackend::recognize_with_detector(const std::filesystem::path &image_path, OcrTimings *timings) {
    // 只上传拼图，原图在本地解码后直接交给检测模型。
    OcrResult result;
    auto &page = result.page;
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file(_wfopen(image_path.c_str(), L"rb"), std::fclose);
    if (!file) {
        throw std::runtime_error("cannot open OCR image: " + image_path.u8string());
    }
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> image(
        stbi_load_from_file(file.get(), &page.image_width, &page.image_height, nullptr, 3), stbi_image_free);
    file.reset();
    if (!image) {
        throw std::runtime_error("cannot decode OCR image: " + image_path.u8string());
    }
    const auto start = timings ? Clock::now() : Clock::time_point{};
    const auto detected = detection_->detector.detect(image.get(), page.image_width, page.image_height);
    if (timings) {
        timings->page_detection.elapsed = Clock::now() - start;
        timings->page_detection.calls = 1;
    }

    std::vector<NumberedTextBox> boxes;
    boxes.reserve(detected.size());
    for (const auto &box : detected) {
        if (box.left < box.right && box.top < box.bottom) {
            boxes.push_back({boxes.size() + 1, box});
        }
    }
    std::vector<std::optional<std::string>> texts(boxes.size());
    for (std::size_t begin = 0; begin < boxes.size(); begin += max_boxes_per_request) {
        const auto end = std::min(begin + max_boxes_per_request, boxes.size());
        const std::vector<NumberedTextBox> batch(boxes.begin() + begin, boxes.begin() + end);
        auto unresolved = recognize_batch(client_, image.get(), result, batch, texts, timings);
        if (!unresolved.empty()) {
            unresolved = recognize_batch(client_, image.get(), result, unresolved, texts, timings);
            if (!unresolved.empty()) {
                throw std::runtime_error("multimodal OCR could not resolve input IDs " + list_ids(unresolved));
            }
        }
    }
    page.regions.reserve(boxes.size());
    for (const auto &region : boxes) {
        const auto &box = region.box;
        auto text = std::move(texts[region.id - 1].value());
        const bool accepted = !text.empty();
        const auto crop = OcrCropGeometry::from_rectangle({box.left, box.top, box.right, box.bottom});
        OcrRecognition recognition{box, crop, std::move(text), -1.0f, accepted, false};
        page.regions.push_back({box, {}, {std::move(recognition)}});
    }
    return result;
}
