#pragma once

#include <QBasicTimer>
#include <QPainter>
#include <QWidget>

class ProgressSpinner final : public QWidget {
public:
    explicit ProgressSpinner(QWidget *parent) : QWidget(parent) { setFixedSize(30, 30); }

private:
    void showEvent(QShowEvent *) override { timer_.start(35, this); }
    void hideEvent(QHideEvent *) override { timer_.stop(); }
    void timerEvent(QTimerEvent *) override {
        angle_ = (angle_ - 16 * 16) % (360 * 16);
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF track = QRectF(rect()).adjusted(3, 3, -3, -3);
        painter.setPen(QPen(palette().color(QPalette::Mid), 2));
        painter.drawEllipse(track);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 3, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(track, angle_, 104 * 16);
    }

    QBasicTimer timer_;
    int angle_ = 0;
};
