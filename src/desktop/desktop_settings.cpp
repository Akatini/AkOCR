#include "desktop_settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

QString DesktopSettings::migrate_ocr_config(const QString &application_directory) {
    QSettings saved;
    const QDir executable(application_directory);
    const QDir destination(executable.filePath("config"));
    if (saved.value("ocr/config_migrated").toString() == destination.absolutePath()) {
        return {};
    }

    auto parent = executable;
    parent.cdUp();
    const auto legacy_path = saved.value("ocr/config").toString().trimmed();
    const QDir source(legacy_path.isEmpty() ? parent.filePath("config") : legacy_path);
    if (source != destination) {
        const auto copy = [&](const QString &from, const QString &to) {
            const auto target = destination.filePath(to);
            if (QFileInfo(source.filePath(from)).isFile() && !QFileInfo::exists(target) &&
                (!QDir().mkpath(destination.absolutePath()) || !QFile::copy(source.filePath(from), target))) {
                return QDir::toNativeSeparators(target);
            }
            return QString{};
        };
        for (const auto *file : {"ocr.dev.yaml", "ocr.user.yaml", "ocr.providers.local.yaml"}) {
            if (const auto failed = copy(QLatin1String(file), QLatin1String(file)); !failed.isEmpty()) {
                return failed;
            }
        }
        // Some installs placed their own credentials in ocr.yaml before local overrides were added.
        QFile previous(source.filePath("ocr.yaml"));
        QFile defaults(destination.filePath("ocr.yaml"));
        if (previous.open(QIODevice::ReadOnly) &&
            (!defaults.open(QIODevice::ReadOnly) || previous.readAll() != defaults.readAll())) {
            if (const auto failed = copy("ocr.yaml", "ocr.dev.yaml"); !failed.isEmpty()) {
                return failed;
            }
        }
    }
    saved.setValue("ocr/config_migrated", destination.absolutePath());
    return {};
}

DesktopSettings DesktopSettings::load() {
    const QSettings saved;
    const QDir executable(QCoreApplication::applicationDirPath());
    auto model_directory = executable;
    if (!model_directory.exists("assets/models")) {
        model_directory.cdUp();
    }
    const QDir legacy_models(saved.value("ocr/models", model_directory.filePath("assets/models")).toString());
    const auto backend = saved.value("ocr/backend", 0).toInt();
    const auto device = saved.value("ocr/device", static_cast<int>(OcrExecutionProvider::automatic)).toInt();
    auto provider = saved.value("ocr/provider").toString();
    if (provider.isEmpty()) {
        if (backend == static_cast<int>(DesktopOcrBackend::cloud_ocr)) {
            provider = "tencent";
        } else if (backend == static_cast<int>(DesktopOcrBackend::multimodal) ||
                   backend == static_cast<int>(DesktopOcrBackend::multimodal_with_detector)) {
            provider = "deepseek";
        }
    }
    const auto executable_override = saved.value("translation/executable").toString();
    const auto default_port = DesktopTranslationSettings::default_port;
    const auto legacy_port = saved.value("translation/port", default_port).toInt();
    // Keep a custom managed port, but migrate the old default to the new one.
    const auto initial_listen_port = !executable_override.isEmpty() && legacy_port != 8080 ? legacy_port : default_port;
    return {
        static_cast<DesktopOcrBackend>(qBound(0, backend, 3)),
        static_cast<OcrExecutionProvider>(qBound(0, device, 2)),
        saved.value("ocr/detector", legacy_models.filePath("PP-OCRv5_server_det_infer.onnx")).toString(),
        saved.value("ocr/recognizer", legacy_models.filePath("PP-OCRv5_server_rec_infer.onnx")).toString(),
        saved.value("ocr/dictionary", legacy_models.filePath("ppocrv5_dict.txt")).toString(),
        executable.filePath("config"),
        saved.value("ocr/supplier", provider).toString(),
        saved.value("translation/language", QStringLiteral("简体中文")).toString(),
        CaptureShortcut::from_string(saved.value("capture/hotkey", "Ctrl+Alt+A").toString()),
        {
            saved.value("translation/mode").toString() == "existing" ? DesktopTranslationMode::existing
                                                                     : DesktopTranslationMode::managed,
            qBound(1, saved.value("translation/listen_port", initial_listen_port).toInt(), 65535),
            qBound(1, saved.value("translation/existing_port", legacy_port).toInt(), 65535),
            executable_override,
            saved.value("translation/model").toString()
        },
        saved.value("capture/pin_image_glow", true).toBool(),
        saved.value("ocr/auto_translate_selection", true).toBool()
    };
}

void DesktopSettings::save() const {
    QSettings target;
    target.setValue("ocr/backend", static_cast<int>(backend));
    target.setValue("ocr/device", static_cast<int>(device));
    target.setValue("ocr/detector", detector);
    target.setValue("ocr/recognizer", recognizer);
    target.setValue("ocr/dictionary", dictionary);
    target.setValue("ocr/supplier", provider);
    target.setValue("ocr/auto_translate_selection", auto_translate_selection);
    target.setValue("translation/language", language);
    target.setValue("capture/hotkey", hotkey.to_string());
    target.setValue("capture/pin_image_glow", pin_image_glow);
    target.setValue("translation/mode", translation.mode == DesktopTranslationMode::managed ? "managed" : "existing");
    target.setValue("translation/listen_port", translation.listen_port);
    target.setValue("translation/existing_port", translation.existing_port);
    target.setValue("translation/executable", translation.executable);
    target.setValue("translation/model", translation.model);
}
