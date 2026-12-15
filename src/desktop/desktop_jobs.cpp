#include "desktop_jobs.h"

#include <QTemporaryDir>

#include <stdexcept>
#include <utility>

#include "app/ocr_application.h"
#include "translation/engine.h"

DesktopJobs::DesktopJobs(std::filesystem::path model_directory)
    : worker_(new QObject), model_directory_(std::move(model_directory)) {
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.start();
}

DesktopJobs::~DesktopJobs() {
    thread_.quit();
    thread_.wait();
}

bool DesktopJobs::submit(QImage image, DesktopTask task, QString language, int translation_port) {
    if (busy_) {
        return false;
    }
    busy_ = true;
    QMetaObject::invokeMethod(worker_, [this, image = std::move(image), task, language = std::move(language), translation_port] {
        QString text;
        QString error;
        QImage translated_image;
        qsizetype skipped = 0;
        try {
            QTemporaryDir directory;
            if (!directory.isValid()) {
                throw std::runtime_error("无法创建截图临时目录");
            }
            const auto filename = directory.filePath("capture.png");
            if (!image.save(filename, "PNG")) {
                throw std::runtime_error("无法写入截图");
            }
            if (!engine_) {
                engine_.reset(new OcrEngine(OcrEngine::local({
                    model_directory_ / "PP-OCRv5_server_det_infer.onnx",
                    model_directory_ / "PP-OCRv5_server_rec_infer.onnx",
                    model_directory_ / "ppocrv5_dict.txt"
                }, {}, {OcrExecutionProvider::automatic})));
            }
            OcrApplication app(*engine_);
            const std::filesystem::path path(filename.toStdWString());
            if (task == DesktopTask::recognize) {
                text = QString::fromStdString(app.recognize_image(path).text);
            } else {
                if (translation_port < 1 || translation_port > 65535) {
                    throw std::invalid_argument("翻译服务端口超出范围");
                }
                const auto translator = TranslationEngine::local(static_cast<std::uint16_t>(translation_port));
                if (task == DesktopTask::translate_text) {
                    text = QString::fromStdString(app.translate_image_text(path, language.toStdString(), translator));
                } else {
                    const auto result = app.translate_image(path, language.toStdString(), translator);
                    const auto &rgb = result.image;
                    translated_image = QImage(rgb.pixels.data(), rgb.width, rgb.height,
                                              static_cast<qsizetype>(rgb.width) * 3, QImage::Format_RGB888).copy();
                    text = QString::fromStdString(result.text);
                    skipped = static_cast<qsizetype>(result.skipped.size());
                }
            }
        } catch (const std::exception &exception) {
            error = QString::fromUtf8(exception.what());
        }
        QMetaObject::invokeMethod(this, [this, text, error, translated_image, skipped] {
            busy_ = false;
            emit completed(text, error, translated_image, skipped);
        });
    });
    return true;
}
