#pragma once

#include "translation/tencent_backend.h"

#include <QNetworkAccessManager>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>

struct DesktopTranslationSettings;
struct DesktopSettings;
class QNetworkReply;
class QPlainTextEdit;

class SelectionTranslation final : public QWidget {
public:
    using ServiceReady = std::function<void(quint16, const QString &)>;
    using PrepareService = std::function<void(const DesktopTranslationSettings &, QObject &, ServiceReady)>;

    SelectionTranslation(QPlainTextEdit &source, PrepareService prepare_service, QWidget *parent);
    ~SelectionTranslation() override;

private:
    void selection_changed();
    void translate_selection();
    void request_translation(quint16 port, const QString &language);
    void request_cloud_translation(const DesktopSettings &settings);
    void request_model_translation(const DesktopSettings &settings);
    void post_remote(const net::HttpsEndpoint &endpoint, const std::string &headers, const std::string &payload,
                     int timeout_ms, std::function<void(unsigned long, std::string_view)> receive);
    void send_cloud_part();
    void queue_cloud_part();
    void cancel_request();
    void show_text(const QString &text);

    QPlainTextEdit &source_;
    PrepareService prepare_service_;
    QWidget *loading_;
    QPlainTextEdit *output_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer debounce_;
    QTimer cloud_timer_;
    std::unique_ptr<TencentTranslationBackend> cloud_backend_;
    std::string cloud_source_;
    std::vector<TencentTranslationBackend::TextPart> cloud_parts_;
    std::size_t cloud_part_ = 0;
    std::string cloud_target_;
    std::string cloud_result_;
    QString selection_;
    quint64 revision_ = 0;
    bool preparing_ = false;
};
