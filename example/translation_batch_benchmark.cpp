#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "app/ocr_application.h"
#include "config/translation_yaml_store.h"
#include "image_png.h"
#include "port_argument.h"
#include "translation/context.h"
#include "utf8_argument.h"

namespace {

using Clock = std::chrono::steady_clock;
constexpr auto chinese = u8"简体中文";
constexpr auto english = u8"英语";

void compare_text(const TranslationEngine &sequential, const TranslationEngine &grouped) {
    struct Case {
        const char *name;
        const char *language;
        std::vector<std::string> texts;
    };
    const Case cases[]{
        {"Release handover", chinese, {
            "Keep the old Git repository read-only until the release manager confirms that v2.4.1 is present in the new repository.",
            "Branch",
            "It must point to the same commit after the migration. If it does not, do not restart the service.",
            u8"先将 useGPU 设为 false，再点击 sAvE cHaNgEs。配置以 README.md 为准。",
            "Only after the build passes should you re-enable it and notify the release manager."
        }},
        {"Banking portal", chinese, {
            "Your bank account is moving to the new online portal. The old portal will accept no transfers after Friday at 18:30.",
            "Branch",
            "Select the one where you opened the account. If it is closed, contact support before requesting a transfer.",
            u8"旧系统仅供查询。",
            "The limit is USD 2,500 per day, not per transaction."
        }},
        {"Service recovery", english, {
            u8"升级到 v2.4.1 后，若客户端仍显示 CONNECTION LOST，先检查网关的健康状态。",
            u8"回滚",
            u8"只有连续三次健康检查失败时才执行这一步，并保留 README.md 中列出的环境变量。",
            u8"恢复后把 useGPU 设回 true。两个日志文件都需要交给值班工程师。",
            u8"在服务恢复前请勿清除缓存。"
        }}
    };
    for (const auto &fixture : cases) {
        const TranslationContext context(fixture.texts, 2048);
        TranslationRequestCounts sequential_counts, grouped_counts;
        const auto measure = [&](const TranslationEngine &engine, TranslationRequestCounts &counts,
                                  const char *mode) {
            const auto start = Clock::now();
            auto result = engine.translate_region(context, fixture.language, &counts);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
            std::cout << fixture.name << " / " << mode << ": " << ms.count() << " ms, "
                      << counts.groups << " group, " << counts.single_blocks << " single, "
                      << counts.fallback_blocks << " fallback\n";
            return result;
        };
        const auto baseline = measure(sequential, sequential_counts, "sequential");
        const auto batch = measure(grouped, grouped_counts, "grouped");
        for (std::size_t index = 0; index < fixture.texts.size(); ++index) {
            std::cout << index + 1 << ". " << fixture.texts[index] << "\n   sequential: " << baseline[index]
                      << "\n   grouped:    " << batch[index] << '\n';
        }
        std::cout << std::endl;
    }
}

void compare_image(const TranslationEngine &sequential, const TranslationEngine &grouped,
                   const std::filesystem::path &source, const std::filesystem::path &output) {
    if (!std::filesystem::is_directory(output)) {
        throw std::invalid_argument("the output directory must already exist");
    }
    const auto models = std::filesystem::path("assets/models");
    auto engine = OcrEngine::local({models / "PP-OCRv5_server_det_infer.onnx",
                                    models / "PP-OCRv5_server_rec_infer.onnx", models / "ppocrv5_dict.txt"},
                                   {}, {OcrExecutionProvider::automatic});
    OcrApplication app(engine);
    app.recognize_image(source);
    const auto run = [&](const TranslationEngine &translator, const char *label) {
        auto path = output / (source.stem().u8string() + "-" + label + ".png");
        if (std::filesystem::exists(path) && std::filesystem::equivalent(source, path)) {
            throw std::invalid_argument("output image must differ from source");
        }
        const auto start = Clock::now();
        const auto result = app.translate_image(source, chinese, translator);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
        std::cout << label << " image: " << ms.count() << " ms, " << result.edited_lines << " lines repainted, "
                  << result.skipped.size() << " skipped, " << result.translation_requests.groups << " group, "
                  << result.translation_requests.single_blocks << " single, " << result.translation_requests.fallback_blocks
                  << " fallback\n" << result.text << std::endl;
        for (const auto &issue : result.skipped) {
            std::cout << "Line " << issue.line_index + 1 << ": " << issue.reason << '\n';
        }
        save_png(result.image, path);
    };
    run(sequential, "sequential");
    run(grouped, "grouped");
}

} // namespace

int wmain(int argc, wchar_t **argv) try {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 3 && argc != 5) {
        std::cerr << "Usage: translation_batch_benchmark local PORT [IMAGE OUTPUT_DIR]\n"
                  << "       translation_batch_benchmark PROTOCOL CONFIG_DIR [IMAGE OUTPUT_DIR]\n";
        return 2;
    }
    const auto backend = utf8_argument(argv[1]);
    const auto make = [&](TranslationBatchMode mode) {
        if (backend == "local") {
            return TranslationEngine::local(parse_port(utf8_argument(argv[2])), mode);
        }
        const TranslationYamlStore store{std::filesystem::path(argv[2])};
        return TranslationEngine::language_model(store.model_credentials(backend), store.model_provider(backend), mode);
    };
    const auto sequential = make(TranslationBatchMode::sequential);
    const auto grouped = make(TranslationBatchMode::grouped);
    if (argc == 3) {
        compare_text(sequential, grouped);
    } else {
        compare_image(sequential, grouped, argv[3], argv[4]);
    }
    return 0;
} catch (const std::exception &error) {
    std::cerr << "Translation benchmark error: " << error.what() << '\n';
    return 1;
}
