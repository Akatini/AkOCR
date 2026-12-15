#pragma once

#include <QKeySequence>
#include <QString>

#include "ocr/engine.h"

enum class DesktopOcrBackend { local, tencent, multimodal, multimodal_with_detector };

struct DesktopSettings {
    DesktopOcrBackend backend;
    OcrExecutionProvider device;
    QString models;
    QString config;
    QString provider;
    QString language;
    int port;
    QKeySequence hotkey;
    QString translation_executable;
    QString translation_model;

    static DesktopSettings load();
    void save() const;
};
