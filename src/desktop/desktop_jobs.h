#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

#include <filesystem>
#include <memory>

class OcrEngine;

enum class DesktopTask { recognize, translate_text, translate_image };

class DesktopJobs final : public QObject {
    Q_OBJECT

public:
    explicit DesktopJobs(std::filesystem::path model_directory);
    ~DesktopJobs() override;

    bool submit(QImage image, DesktopTask task, QString language, int translation_port);

signals:
    void completed(const QString &text, const QString &error, const QImage &image, qsizetype skipped);

private:
    QThread thread_;
    QObject *worker_;
    std::filesystem::path model_directory_;
    std::unique_ptr<OcrEngine> engine_;
    bool busy_ = false;
};
