#include "desktop_settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>

DesktopSettings DesktopSettings::load() {
    const QSettings saved;
    const QDir executable(QCoreApplication::applicationDirPath());
    auto model_directory = executable;
    auto config_directory = executable;
    if (!model_directory.exists("assets/models")) {
        model_directory.cdUp();
    }
    if (!config_directory.exists("config/ocr.yaml")) {
        config_directory.cdUp();
    }
    const auto backend = saved.value("ocr/backend", 0).toInt();
    const auto device = saved.value("ocr/device", static_cast<int>(OcrExecutionProvider::automatic)).toInt();
    return {
        static_cast<DesktopOcrBackend>(qBound(0, backend, 3)),
        static_cast<OcrExecutionProvider>(qBound(0, device, 2)),
        saved.value("ocr/models", model_directory.filePath("assets/models")).toString(),
        saved.value("ocr/config", config_directory.filePath("config")).toString(),
        saved.value("ocr/provider").toString(),
        saved.value("translation/language", QStringLiteral("简体中文")).toString(),
        qBound(1, saved.value("translation/port", 8080).toInt(), 65535),
        QKeySequence::fromString(saved.value("capture/hotkey", "Ctrl+Alt+A").toString(), QKeySequence::PortableText),
        saved.value("translation/executable").toString(),
        saved.value("translation/model").toString()
    };
}

void DesktopSettings::save() const {
    QSettings target;
    target.setValue("ocr/backend", static_cast<int>(backend));
    target.setValue("ocr/device", static_cast<int>(device));
    target.setValue("ocr/models", models);
    target.setValue("ocr/config", config);
    target.setValue("ocr/provider", provider);
    target.setValue("translation/language", language);
    target.setValue("translation/port", port);
    target.setValue("capture/hotkey", hotkey.toString(QKeySequence::PortableText));
    target.setValue("translation/executable", translation_executable);
    target.setValue("translation/model", translation_model);
}
