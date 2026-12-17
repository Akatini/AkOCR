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
    const auto executable_override = saved.value("translation/executable").toString();
    const auto default_port = DesktopTranslationSettings::default_port;
    const auto legacy_port = saved.value("translation/port", default_port).toInt();
    // Keep a custom managed port, but migrate the old default to the new one.
    const auto initial_listen_port = !executable_override.isEmpty() && legacy_port != 8080 ? legacy_port : default_port;
    return {
        static_cast<DesktopOcrBackend>(qBound(0, backend, 3)),
        static_cast<OcrExecutionProvider>(qBound(0, device, 2)),
        saved.value("ocr/models", model_directory.filePath("assets/models")).toString(),
        saved.value("ocr/config", config_directory.filePath("config")).toString(),
        saved.value("ocr/provider").toString(),
        saved.value("translation/language", QStringLiteral("简体中文")).toString(),
        QKeySequence::fromString(saved.value("capture/hotkey", "Ctrl+Alt+A").toString(), QKeySequence::PortableText),
        {
            saved.value("translation/mode").toString() == "existing" ? DesktopTranslationMode::existing
                                                                     : DesktopTranslationMode::managed,
            qBound(1, saved.value("translation/listen_port", initial_listen_port).toInt(), 65535),
            qBound(1, saved.value("translation/existing_port", legacy_port).toInt(), 65535),
            executable_override,
            saved.value("translation/model").toString()
        },
        saved.value("capture/pin_image_glow", true).toBool()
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
    target.setValue("capture/hotkey", hotkey.toString(QKeySequence::PortableText));
    target.setValue("capture/pin_image_glow", pin_image_glow);
    target.setValue("translation/mode", translation.mode == DesktopTranslationMode::managed ? "managed" : "existing");
    target.setValue("translation/listen_port", translation.listen_port);
    target.setValue("translation/existing_port", translation.existing_port);
    target.setValue("translation/executable", translation.executable);
    target.setValue("translation/model", translation.model);
}
