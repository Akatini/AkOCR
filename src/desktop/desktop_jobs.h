#pragma once

#include <QImage>
#include <QObject>
#include <QThread>

#include <filesystem>
#include <memory>

class OcrEngine;

class DesktopJobs final : public QObject {
    Q_OBJECT

public:
    explicit DesktopJobs(std::filesystem::path model_directory);
    ~DesktopJobs() override;

    bool recognize(QImage image);

signals:
    void completed(const QString &text, const QString &error);

private:
    QThread thread_;
    QObject *worker_;
    std::filesystem::path model_directory_;
    std::unique_ptr<OcrEngine> engine_;
    bool busy_ = false;
};
