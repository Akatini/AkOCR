#pragma once

#include <QNetworkAccessManager>
#include <QTimer>
#include <QWidget>

#include <functional>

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
    void request_model_translation(const DesktopSettings &settings);
    void cancel_request();
    void show_text(const QString &text);

    QPlainTextEdit &source_;
    PrepareService prepare_service_;
    QWidget *loading_;
    QPlainTextEdit *output_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer debounce_;
    QString selection_;
    quint64 revision_ = 0;
    bool preparing_ = false;
};
