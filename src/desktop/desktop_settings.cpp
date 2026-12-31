#include "desktop_settings.h"
#include "config/yaml_config_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>

QString DesktopSettings::migrate_ocr_config(const QString &application_directory) {
    QSettings saved;
    const QDir executable(application_directory);
    const QDir destination(executable.filePath("config"));
    const auto migrate_protocol = [&] {
        if (saved.value("ocr/protocol_config_migrated").toString() == destination.absolutePath()) {
            return QString{};
        }
        const auto backend = saved.value("ocr/backend").toInt();
        const bool multimodal = backend == static_cast<int>(DesktopOcrBackend::multimodal) ||
                                backend == static_cast<int>(DesktopOcrBackend::multimodal_with_detector);
        const auto legacy = multimodal ? saved.value("ocr/supplier", saved.value("ocr/provider", "deepseek")).toString()
                                       : QStringLiteral("deepseek");
        try {
            const std::filesystem::path directory(destination.absolutePath().toStdWString());
            if (QFileInfo(destination.filePath("ocr.providers.yaml")).isFile()) {
                migrate_multimodal_protocol_config(directory, legacy.isEmpty() ? "deepseek" : legacy.toStdString());
                saved.setValue("ocr/protocol_config_migrated", destination.absolutePath());
            }
        } catch (const std::exception &) {
            return destination.absolutePath();
        }
        return QString{};
    };
    if (saved.value("ocr/config_migrated").toString() == destination.absolutePath()) {
        return migrate_protocol();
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
    return migrate_protocol();
}

DesktopSettings DesktopSettings::load() {
    const QSettings saved;
    const QDir executable(QCoreApplication::applicationDirPath());
    const auto legacy_model_directory = saved.value("ocr/models").toString().trimmed();
    const QDir legacy_models(legacy_model_directory);
    const auto legacy_model_path = [&](const QString &filename) {
        return legacy_model_directory.isEmpty() ? QString{} : legacy_models.filePath(filename);
    };
    const auto backend = saved.value("ocr/backend", 0).toInt();
    const auto device = saved.value("ocr/device", static_cast<int>(OcrExecutionProvider::automatic)).toInt();
    auto provider = saved.value("ocr/provider").toString();
    if (provider.isEmpty()) {
        if (backend == static_cast<int>(DesktopOcrBackend::cloud_ocr)) {
            provider = "tencent";
        }
    }
    provider = saved.value("ocr/supplier", provider).toString();
    if (backend == static_cast<int>(DesktopOcrBackend::multimodal) ||
        backend == static_cast<int>(DesktopOcrBackend::multimodal_with_detector)) {
        provider = provider == "anthropic" ? QStringLiteral("anthropic") : QStringLiteral("openai");
    }
    const auto executable_override = saved.value("translation/executable").toString();
    const auto default_port = DesktopTranslationSettings::default_port;
    const auto legacy_port = saved.value("translation/port", default_port).toInt();
    // Keep a custom managed port, but migrate the old default to the new one.
    const auto initial_listen_port = !executable_override.isEmpty() && legacy_port != 8080 ? legacy_port : default_port;
    const auto translation_backend = saved.value("translation/backend").toString();
    const auto translation_protocol = saved.value("translation/protocol").toString() == "anthropic"
        ? QStringLiteral("anthropic") : QStringLiteral("openai");
    const auto batch_mode = static_cast<TranslationBatchMode>(saved.value("translation/batch_mode").toInt());
    const auto color_scheme = static_cast<Qt::ColorScheme>(saved.value("global/color_scheme").toInt());
    auto magnifier_hotkey = CaptureShortcut::from_string(saved.value("magnifier/hotkey", "Alt+T").toString());
    // 旧版本没有触发方式字段，当时默认是 F8；升级后把这一旧默认值迁移到 Alt+T。
    if (!saved.contains("magnifier/mode") && magnifier_hotkey.to_string() == "F8") {
        magnifier_hotkey = CaptureShortcut::from_string("Alt+T");
    }
    if (!magnifier_hotkey.is_valid()) {
        magnifier_hotkey = CaptureShortcut::from_string("Alt+T");
    }
    const auto magnifier_mode = saved.value("magnifier/mode").toString() == "hold"
        ? MagnifierMode::hold : MagnifierMode::toggle;
    return {
        static_cast<DesktopOcrBackend>(qBound(0, backend, 3)),
        static_cast<OcrExecutionProvider>(qBound(0, device, 2)),
        saved.value("ocr/detector", legacy_model_path("PP-OCRv5_server_det_infer.onnx")).toString(),
        saved.value("ocr/recognizer", legacy_model_path("PP-OCRv5_server_rec_infer.onnx")).toString(),
        saved.value("ocr/dictionary", legacy_model_path("ppocrv5_dict.txt")).toString(),
        executable.filePath("config"),
        provider,
        saved.value("translation/language", QStringLiteral("简体中文")).toString(),
        CaptureShortcut::from_string(saved.value("capture/hotkey", "Ctrl+Alt+A").toString()),
        {
            qBound(1, saved.value("translation/listen_port", initial_listen_port).toInt(), 65535),
            saved.value("translation/model").toString(),
            translation_backend == "language_model" ? DesktopTranslationBackend::language_model
                                                    : DesktopTranslationBackend::local,
            translation_protocol,
            batch_mode == TranslationBatchMode::sequential || batch_mode == TranslationBatchMode::grouped
                ? batch_mode : TranslationBatchMode::automatic
        },
        saved.value("capture/pin_image_glow", true).toBool(),
        saved.value("ocr/auto_translate_selection", true).toBool(),
        saved.value("capture/color_format").toString() == "hsv" ? CaptureColorFormat::hsv : CaptureColorFormat::rgb,
        color_scheme == Qt::ColorScheme::Light || color_scheme == Qt::ColorScheme::Dark ? color_scheme : Qt::ColorScheme::Unknown,
        saved.value("magnifier/enabled", true).toBool(),
        magnifier_mode,
        magnifier_hotkey
    };
}

void DesktopSettings::save() const {
    QSettings target;
    target.setValue("global/color_scheme", static_cast<int>(color_scheme));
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
    target.setValue("capture/color_format", capture_color_format == CaptureColorFormat::hsv ? "hsv" : "rgb");
    target.setValue("translation/listen_port", translation.listen_port);
    target.remove("translation/mode");
    target.remove("translation/existing_port");
    target.remove("translation/executable");
    target.setValue("translation/model", translation.model);
    target.setValue("translation/backend", translation.backend == DesktopTranslationBackend::language_model
                                                  ? "language_model" : "local");
    target.remove("translation/provider");
    target.setValue("translation/protocol", translation.protocol);
    target.setValue("translation/batch_mode", static_cast<int>(translation.batch_mode));
    target.setValue("magnifier/enabled", magnifier_enabled);
    target.setValue("magnifier/mode", magnifier_mode == MagnifierMode::hold ? "hold" : "toggle");
    target.setValue("magnifier/hotkey", magnifier_hotkey.to_string());
}
