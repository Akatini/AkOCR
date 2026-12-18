#include "desktop_jobs.h"
#include "translation_service.h"

#include <QTemporaryDir>
#include <QFileInfo>
#include <QPointer>

#include <stdexcept>
#include <utility>

#include "app/ocr_application.h"
#include "config/yaml_config_store.h"
#include "config/translation_yaml_store.h"
#include "translation/engine.h"

DesktopJobs::DesktopJobs() : worker_(new QObject) {
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    thread_.start();
}

DesktopJobs::~DesktopJobs() {
    thread_.requestInterruption();
    thread_.quit();
    thread_.wait();
}

OcrEngine &DesktopJobs::engine_for(const DesktopSettings &options, DesktopTask task) {
    const auto path_for = [](const QString &path, const QString &label) {
        const QFileInfo file(path);
        if (!file.isFile()) {
            throw std::invalid_argument(tr("找不到%1，请在设置中选择文件。\n%2").arg(label, path).toStdString());
        }
        return std::filesystem::path(file.absoluteFilePath().toStdWString());
    };
    const auto key = QString::number(static_cast<int>(options.device)) + '\n' +
        options.detector + '\n' + options.recognizer + '\n' + options.dictionary;
    if (engine_ && engine_key_ == key && options.backend == DesktopOcrBackend::local) {
        return *engine_;
    }
    std::unique_ptr<OcrEngine> engine;
    if (options.backend == DesktopOcrBackend::local) {
        engine.reset(new OcrEngine(OcrEngine::local({
            path_for(options.detector, tr("检测模型")), path_for(options.recognizer, tr("识别模型")),
            path_for(options.dictionary, tr("识别字典"))
        }, {}, {options.device})));
    } else {
        const auto name = options.provider.toStdString();
        if (name.empty()) {
            throw std::invalid_argument("请在设置中选择云服务供应商。");
        }
        const std::filesystem::path directory(options.config.toStdWString());
        const auto config = load_ocr_config(directory);
        const auto providers = load_ocr_providers_config(directory);
        if (options.backend == DesktopOcrBackend::cloud_ocr) {
            if (config.ocr_services.count(name) == 0 || providers.ocr_services.count(name) == 0) {
                throw std::invalid_argument("找不到云服务配置或密钥，请检查所选供应商: " + name);
            }
            engine.reset(new OcrEngine(OcrEngine::tencent_cloud(config.ocr_services.at(name), providers.ocr_services.at(name))));
        } else {
            if (config.multimodal.count(name) == 0 || providers.multimodal.count(name) == 0) {
                throw std::invalid_argument("找不到多模态服务配置或密钥，请检查所选供应商: " + name);
            }
            const auto &instance = config.multimodal.at(name);
            const auto &provider = providers.multimodal.at(name);
            if (options.backend == DesktopOcrBackend::multimodal_with_detector ||
                (task == DesktopTask::translate_image && QFileInfo(options.detector).isFile())) {
                engine.reset(new OcrEngine(OcrEngine::multimodal_with_detector(instance, provider,
                                             path_for(options.detector, tr("检测模型")))));
            } else {
                engine.reset(new OcrEngine(OcrEngine::multimodal(instance, provider)));
            }
        }
    }
    engine_ = std::move(engine);
    engine_key_ = key;
    return *engine_;
}

std::uint16_t DesktopJobs::prepare_translation(const DesktopTranslationSettings &options) {
    if (!service_) {
        service_ = new TranslationService(worker_);
    }
    const auto port = service_->prepare(options);
    const auto alias = service_->model_alias();
    QMetaObject::invokeMethod(this, [this, options, alias] {
        managed_translation_ = options;
        managed_alias_ = alias;
    });
    return port;
}

TranslationEngine DesktopJobs::translator_for(const DesktopSettings &options) {
    if (options.translation.backend == DesktopTranslationBackend::local) {
        return TranslationEngine::local(prepare_translation(options.translation));
    }
    const TranslationYamlStore store(std::filesystem::path(options.config.toStdWString()));
    if (options.translation.backend == DesktopTranslationBackend::language_model) {
        const auto protocol = options.translation.protocol.toStdString();
        return TranslationEngine::language_model(store.model_credentials(protocol), store.model_provider(protocol));
    }
    const auto name = options.translation.provider.toStdString();
    return TranslationEngine::tencent_cloud(store.credentials(name), store.provider(name));
}

QString DesktopJobs::managed_alias_for(const DesktopTranslationSettings &options) const {
    if (options.listen_port == managed_translation_.listen_port && options.model == managed_translation_.model) {
        return managed_alias_;
    }
    return {};
}

void DesktopJobs::prepare_selection_translation(DesktopTranslationSettings options, QObject &context,
                                                std::function<void(quint16, const QString &)> finished) {
    if (busy_) {
        finished(0, tr("后台任务正在使用翻译服务，请稍后重新选择文字。"));
        return;
    }
    busy_ = true;
    QMetaObject::invokeMethod(worker_, [this, options = std::move(options), context = QPointer<QObject>(&context),
                                       finished = std::move(finished)] {
        quint16 port = 0;
        QString error;
        try {
            port = prepare_translation(options);
        } catch (const std::exception &exception) {
            error = QString::fromUtf8(exception.what());
        }
        QMetaObject::invokeMethod(this, [this, context, port, error, finished] {
            busy_ = false;
            if (context) {
                finished(port, error);
            }
        });
    });
}

bool DesktopJobs::check_translation_service(DesktopTranslationSettings options) {
    if (busy_) {
        return false;
    }
    busy_ = true;
    QMetaObject::invokeMethod(worker_, [this, options = std::move(options)] {
        quint16 port = 0;
        QString error;
        try {
            port = prepare_translation(options);
        } catch (const std::exception &exception) {
            error = QString::fromUtf8(exception.what());
        }
        QMetaObject::invokeMethod(this, [this, port, error] {
            busy_ = false;
            emit translation_service_checked(port, error);
        });
    });
    return true;
}

bool DesktopJobs::submit(QImage image, DesktopTask task, DesktopSettings options) {
    if (busy_) {
        return false;
    }
    busy_ = true;
    QMetaObject::invokeMethod(worker_, [this, image = std::move(image), task, options = std::move(options)] {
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
            OcrApplication app(engine_for(options, task));
            const std::filesystem::path path(filename.toStdWString());
            if (task == DesktopTask::recognize) {
                text = QString::fromStdString(app.recognize_image(path).text);
            } else {
                const auto translator = translator_for(options);
                if (task == DesktopTask::translate_text) {
                    text = QString::fromStdString(app.translate_image_text(path, options.language.toStdString(), translator));
                } else {
                    const auto result = app.translate_image(path, options.language.toStdString(), translator);
                    text = QString::fromStdString(result.text);
                    skipped = static_cast<qsizetype>(result.skipped.size());
                    if (result.edited_lines > 0) {
                        const auto &rgb = result.image;
                        translated_image = QImage(rgb.pixels.data(), rgb.width, rgb.height,
                                                  static_cast<qsizetype>(rgb.width) * 3, QImage::Format_RGB888).copy();
                    }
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
