#pragma once

#include <QNetworkAccessManager>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class DesktopJobs;
class QNetworkReply;
class QPlainTextEdit;

class SelectionTranslation final : public QWidget {
public:
    SelectionTranslation(QPlainTextEdit &source, DesktopJobs &jobs, QWidget *parent);
    ~SelectionTranslation() override;

private:
    void selection_changed();
    void translate_selection();
    void request_translation(quint16 port, const QString &language);
    void cancel_request();
    void show_text(const QString &text);

    QPlainTextEdit &source_;
    QPointer<DesktopJobs> jobs_;
    QWidget *loading_;
    QPlainTextEdit *output_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer debounce_;
    QString selection_;
    quint64 revision_ = 0;
    bool preparing_ = false;
};
