#pragma once

#include <QProcess>

struct DesktopSettings;

class TranslationService final : public QObject {
public:
    explicit TranslationService(QObject *parent);
    ~TranslationService() override;
    void prepare(const DesktopSettings &options);

private:
    void stop();

    QProcess process_;
    QString executable_;
    QString model_;
    int port_ = 0;
};
