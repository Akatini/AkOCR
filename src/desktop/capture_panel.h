#pragma once

#include <QImage>
#include <QWidget>

class QLabel;
enum class DesktopTask;

class CapturePanel final : public QWidget {
    Q_OBJECT

public:
    CapturePanel(QImage image, const QRect &area, QWidget *parent = nullptr);
    const QImage &image() const noexcept { return image_; }
    void set_capture(QImage image, const QRect &area);

signals:
    void annotation_requested();
    void task_requested(DesktopTask task);
    void dismissed();

private:
    void closeEvent(QCloseEvent *event) override;
    void save();
    void copy();
    void pin();

    QImage image_;
    QRect area_;
    QLabel *size_label_;
};

void position_capture_toolbar(QWidget &toolbar, const QRect &area);
