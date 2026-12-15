#pragma once

#include <QImage>
#include <QWidget>

class QPushButton;

class CapturePanel final : public QWidget {
    Q_OBJECT

public:
    CapturePanel(QImage image, const QRect &area);
    const QImage &image() const noexcept { return image_; }
    void set_busy(bool busy);

signals:
    void recognize_requested();

private:
    void save();
    void copy();
    void edit();
    void pin();

    QImage image_;
    QRect area_;
    QPushButton *recognize_ = nullptr;
};
