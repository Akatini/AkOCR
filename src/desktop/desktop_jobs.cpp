#include "desktop_jobs.h"

#include <QTemporaryDir>

#include <stdexcept>
#include <utility>

#include "app/ocr_application.h"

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

bool DesktopJobs::recognize(QImage image) {
    if (busy_) {
        return false;
    }
    busy_ = true;
    QMetaObject::invokeMethod(worker_, [this, image = std::move(image)] {
        QString text;
        QString error;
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
            const auto result = app.recognize_image(std::filesystem::path(filename.toStdWString()));
            text = QString::fromStdString(result.text);
        } catch (const std::exception &exception) {
            error = QString::fromUtf8(exception.what());
        }
        QMetaObject::invokeMethod(this, [this, text, error] {
            busy_ = false;
            emit completed(text, error);
        });
    });
    return true;
}
