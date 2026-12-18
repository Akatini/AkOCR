#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

#include <cstdint>
#include <functional>
#include <memory>

#include "desktop_settings.h"

class TranslationService;
class TranslationEngine;

enum class DesktopTask { recognize, translate_text, translate_image };

class DesktopJobs final : public QObject {
    Q_OBJECT

public:
    DesktopJobs();
    ~DesktopJobs() override;

    bool submit(QImage image, DesktopTask task, DesktopSettings options);
    bool check_translation_service(DesktopTranslationSettings options);
    void prepare_selection_translation(DesktopTranslationSettings options, QObject &context,
                                       std::function<void(quint16, const QString &)> finished);
    QString managed_alias_for(const DesktopTranslationSettings &options) const;

signals:
    void completed(const QString &text, const QString &error, const QImage &image, qsizetype skipped);
    void translation_service_checked(quint16 port, const QString &error);

private:
    OcrEngine &engine_for(const DesktopSettings &options, DesktopTask task);
    std::uint16_t prepare_translation(const DesktopTranslationSettings &options);
    TranslationEngine translator_for(const DesktopSettings &options);

    QThread thread_;
    QObject *worker_;
    TranslationService *service_ = nullptr;
    std::unique_ptr<OcrEngine> engine_;
    QString engine_key_;
    DesktopTranslationSettings managed_translation_;
    QString managed_alias_;
    bool busy_ = false;
};
