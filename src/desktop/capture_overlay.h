#pragma once

#include <QImage>
#include <QWidget>

class QScreen;

class CaptureOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit CaptureOverlay(QScreen &screen, QImage screenshot);

signals:
    void captured(const QImage &image, const QRect &desktop_area);

private:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

    QImage screenshot_;
    QPoint origin_;
    QRect selection_;
    bool dragging_ = false;
};
