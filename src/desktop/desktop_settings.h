#pragma once

#include <QString>

#include "capture_shortcut.h"
#include "ocr/engine.h"

enum class DesktopOcrBackend { local, cloud_ocr, multimodal, multimodal_with_detector };
enum class DesktopTranslationBackend { local, cloud, language_model };

struct DesktopTranslationSettings {
    static constexpr int default_port = 17860;

    int listen_port = default_port;
    QString model;
    DesktopTranslationBackend backend = DesktopTranslationBackend::local;
    QString provider = QStringLiteral("tencent");
    QString protocol = QStringLiteral("openai");
};

struct DesktopSettings {
    DesktopOcrBackend backend;
    OcrExecutionProvider device;
    QString detector;
    QString recognizer;
    QString dictionary;
    QString config;
    QString provider;
    QString language;
    CaptureShortcut hotkey;
    DesktopTranslationSettings translation;
    bool pin_image_glow = true;
    bool auto_translate_selection = true;

    static QString migrate_ocr_config(const QString &application_directory);
    static DesktopSettings load();
    void save() const;
};
