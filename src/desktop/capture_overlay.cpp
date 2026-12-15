#include "capture_overlay.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

#include <utility>

CaptureOverlay::CaptureOverlay(QScreen &screen, QImage screenshot)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      screenshot_(std::move(screenshot)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("ak_ocr 截屏"));
    setScreen(&screen);
    setGeometry(screen.geometry());
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
}

void CaptureOverlay::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.drawImage(rect(), screenshot_);
    QRegion shade(rect());
    shade -= selection_;
    painter.setClipRegion(shade);
    painter.fillRect(rect(), QColor(10, 16, 24, 112));
    painter.setClipping(false);
    if (!selection_.isEmpty()) {
        painter.setPen(QPen(QColor("#58a5ff"), 2));
        painter.drawRect(selection_.adjusted(0, 0, -1, -1));
    }
}

void CaptureOverlay::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        close();
    } else {
        QWidget::keyPressEvent(event);
    }
}

void CaptureOverlay::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::RightButton) {
        close();
    } else if (event->button() == Qt::LeftButton) {
        origin_ = event->position().toPoint();
        dragging_ = true;
        selection_ = {};
        update();
    }
}

void CaptureOverlay::mouseMoveEvent(QMouseEvent *event) {
    if (dragging_) {
        selection_ = QRect(origin_, event->position().toPoint()).normalized().intersected(rect());
        update();
    }
}

void CaptureOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (!dragging_ || event->button() != Qt::LeftButton) {
        return;
    }
    dragging_ = false;
    selection_ = QRect(origin_, event->position().toPoint()).normalized().intersected(rect());
    if (selection_.width() < 3 || selection_.height() < 3) {
        selection_ = {};
        update();
        return;
    }
    const double sx = static_cast<double>(screenshot_.width()) / width();
    const double sy = static_cast<double>(screenshot_.height()) / height();
    const int left = qRound(selection_.left() * sx);
    const int top = qRound(selection_.top() * sy);
    const int right = qRound((selection_.right() + 1) * sx);
    const int bottom = qRound((selection_.bottom() + 1) * sy);
    auto image = screenshot_.copy(left, top, right - left, bottom - top);
    image.setDevicePixelRatio(1);
    const QRect desktop_area(mapToGlobal(selection_.topLeft()), selection_.size());
    hide();
    emit captured(image, desktop_area);
    close();
}
