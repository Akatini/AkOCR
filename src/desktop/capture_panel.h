#pragma once

#include <QImage>
#include <QWidget>

class CapturePanel final : public QWidget {
    Q_OBJECT

public:
    CapturePanel(QImage image, const QRect &area);

private:
    void save();
    void copy();
    void edit();
    void pin();

    QImage image_;
    QRect area_;
};
