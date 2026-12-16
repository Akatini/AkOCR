#pragma once

#include <QImage>
#include <QWidget>

enum class DesktopTask;

class CapturePanel final : public QWidget {
    Q_OBJECT

public:
    CapturePanel(QImage image, const QRect &area);
    const QImage &image() const noexcept { return image_; }

signals:
    void task_requested(DesktopTask task);

private:
    void save();
    void copy();
    void edit();
    void pin();

    QImage image_;
    QRect area_;
};
