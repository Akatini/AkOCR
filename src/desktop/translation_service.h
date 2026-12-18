#pragma once

#include <QProcess>

#include <cstdint>
#include <functional>

class QNetworkAccessManager;
struct DesktopTranslationSettings;

class TranslationService final : public QObject {
public:
    explicit TranslationService(QObject *parent);
    ~TranslationService() override;
    std::uint16_t prepare(const DesktopTranslationSettings &options);
    const QString &model_alias() const noexcept { return alias_; }
    static QString configuration_error(const DesktopTranslationSettings &options);

    static void probe(QNetworkAccessManager &client, QObject &context, int port, const QString &alias,
                      std::function<void(bool)> finished);

private:
    void stop();

    QProcess process_;
    QByteArray startup_log_;
    QString model_;
    QString alias_;
    int port_ = 0;
};
