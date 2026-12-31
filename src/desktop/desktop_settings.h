#pragma once

#include <QString>

#include "capture_shortcut.h"
#include "ocr/engine.h"
#include "translation/engine.h"

enum class DesktopOcrBackend { local, cloud_ocr, multimodal, multimodal_with_detector };
enum class DesktopTranslationBackend { local, language_model };
enum class CaptureColorFormat { rgb, hsv };
enum class MagnifierMode { toggle, hold };

inline constexpr int magnifier_hold_delay_ms = 250;

struct DesktopTranslationSettings {
    static constexpr int default_port = 17860;

    int listen_port = default_port;
    QString model;
    DesktopTranslationBackend backend = DesktopTranslationBackend::local;
    QString protocol = QStringLiteral("openai");
    TranslationBatchMode batch_mode = TranslationBatchMode::automatic;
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
    CaptureColorFormat capture_color_format = CaptureColorFormat::rgb;
    Qt::ColorScheme color_scheme = Qt::ColorScheme::Unknown;
    bool magnifier_enabled = true;
    MagnifierMode magnifier_mode = MagnifierMode::toggle;
    CaptureShortcut magnifier_hotkey{QKeyCombination(Qt::AltModifier, Qt::Key_T)};

    static QString migrate_ocr_config(const QString &application_directory);
    static DesktopSettings load();
    void save() const;
};
