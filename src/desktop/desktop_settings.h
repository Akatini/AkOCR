#pragma once

#include <QString>

#include "capture_shortcut.h"
#include "ocr/engine.h"

enum class DesktopOcrBackend { local, cloud_ocr, multimodal, multimodal_with_detector };
enum class DesktopTranslationMode { managed, existing };

struct DesktopTranslationSettings {
    static constexpr int default_port = 17860;

    DesktopTranslationMode mode = DesktopTranslationMode::managed;
    int listen_port = default_port;
    int existing_port = default_port;
    QString executable;
    QString model;

    int port() const noexcept { return mode == DesktopTranslationMode::managed ? listen_port : existing_port; }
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
