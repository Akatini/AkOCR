#pragma once

#include <QProcess>

#include <cstdint>

struct DesktopTranslationSettings;

class TranslationService final : public QObject {
public:
    explicit TranslationService(QObject *parent);
    ~TranslationService() override;
    std::uint16_t prepare(const DesktopTranslationSettings &options);

private:
    void stop();

    QProcess process_;
    QByteArray startup_log_;
    QString executable_;
    QString model_;
    QString alias_;
    int port_ = 0;
};
