#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

#include <memory>

#include "desktop_settings.h"

class TranslationService;

enum class DesktopTask { recognize, translate_text, translate_image };

class DesktopJobs final : public QObject {
    Q_OBJECT

public:
    DesktopJobs();
    ~DesktopJobs() override;

    bool submit(QImage image, DesktopTask task, DesktopSettings options);

signals:
    void completed(const QString &text, const QString &error, const QImage &image, qsizetype skipped);

private:
    OcrEngine &engine_for(const DesktopSettings &options);

    QThread thread_;
    QObject *worker_;
    TranslationService *service_ = nullptr;
    std::unique_ptr<OcrEngine> engine_;
    QString engine_key_;
    bool busy_ = false;
};
