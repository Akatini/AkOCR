#include "capture_overlay.h"

#include "capture_panel.h"
#include "image_windows.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

#include <utility>

namespace {

constexpr int corner_size = 7;
constexpr int corner_hit_radius = 9;
constexpr int minimum_size = 3;
constexpr QPoint no_corner(-1, -1);

} // namespace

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
    if (!annotated_screenshot_.isNull()) {
        painter.setClipRect(selection_);
        painter.drawImage(rect(), annotated_screenshot_);
    }
    QRegion shade(rect());
    shade -= selection_;
    painter.setClipRegion(shade);
    painter.fillRect(rect(), QColor(10, 16, 24, 112));
    painter.setClipping(false);
    if (!selection_.isEmpty()) {
        painter.setPen(QPen(QColor("#58a5ff"), 2));
        painter.drawRect(selection_.adjusted(0, 0, -1, -1));
        if (drag_ != Drag::select && !annotation_) {
            painter.setPen(QColor("#2876ce"));
            painter.setBrush(Qt::white);
            for (const QPoint corner : {selection_.topLeft(), selection_.topRight(),
                                        selection_.bottomLeft(), selection_.bottomRight()}) {
                painter.drawRect(QRect(corner - QPoint(corner_size / 2, corner_size / 2), QSize(corner_size, corner_size)));
            }
        }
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
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    const auto position = event->position().toPoint();
    grabbed_corner_ = corner_at(position);
    if (grabbed_corner_ != no_corner) {
        drag_ = Drag::resize;
        anchor_ = selection_.topLeft() + selection_.bottomRight() - grabbed_corner_;
        grab_offset_ = position - grabbed_corner_;
    } else if (!selection_.contains(position)) {
        drag_ = Drag::select;
        anchor_ = position;
        previous_selection_ = selection_;
        selection_ = {};
    } else {
        return;
    }
    if (panel_) {
        panel_->hide();
    }
    setFocus();
    update();
}

void CaptureOverlay::mouseMoveEvent(QMouseEvent *event) {
    const auto position = event->position().toPoint();
    if (drag_ != Drag::none) {
        update_selection(position);
        update();
    } else {
        update_cursor(position);
    }
}

void CaptureOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (drag_ == Drag::none || event->button() != Qt::LeftButton) {
        return;
    }
    const auto position = event->position().toPoint();
    update_selection(position);
    const bool new_selection = drag_ == Drag::select;
    drag_ = Drag::none;
    if (selection_.width() < minimum_size || selection_.height() < minimum_size) {
        selection_ = previous_selection_;
    } else if (new_selection) {
        annotated_screenshot_ = {};
    }
    if (!selection_.isEmpty()) {
        show_selection_actions();
    }
    update_cursor(position);
    update();
}

QPoint CaptureOverlay::corner_at(const QPoint &position) const {
    if (selection_.isEmpty()) {
        return no_corner;
    }
    QPoint closest = no_corner;
    int closest_distance = 2 * corner_hit_radius * corner_hit_radius + 1;
    for (const QPoint corner : {selection_.topLeft(), selection_.topRight(),
                                selection_.bottomLeft(), selection_.bottomRight()}) {
        const QPoint offset = position - corner;
        if (qAbs(offset.x()) <= corner_hit_radius && qAbs(offset.y()) <= corner_hit_radius) {
            const int distance = QPoint::dotProduct(offset, offset);
            if (distance < closest_distance) {
                closest_distance = distance;
                closest = corner;
            }
        }
    }
    return closest;
}

void CaptureOverlay::update_cursor(const QPoint &position) {
    const auto corner = corner_at(position);
    if (corner == no_corner) {
        setCursor(selection_.contains(position) ? Qt::ArrowCursor : Qt::CrossCursor);
    } else {
        const bool forward_diagonal = corner == selection_.topLeft() || corner == selection_.bottomRight();
        setCursor(forward_diagonal ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
    }
}

void CaptureOverlay::update_selection(const QPoint &position) {
    auto end = position;
    if (drag_ == Drag::resize) {
        end -= grab_offset_;
        const int limit = minimum_size - 1;
        end.setX(grabbed_corner_.x() < anchor_.x() ? qMin(end.x(), anchor_.x() - limit)
                                                   : qMax(end.x(), anchor_.x() + limit));
        end.setY(grabbed_corner_.y() < anchor_.y() ? qMin(end.y(), anchor_.y() - limit)
                                                   : qMax(end.y(), anchor_.y() + limit));
    }
    end.setX(qBound(0, end.x(), width() - 1));
    end.setY(qBound(0, end.y(), height() - 1));
    selection_ = QRect(QPoint(qMin(anchor_.x(), end.x()), qMin(anchor_.y(), end.y())),
                       QPoint(qMax(anchor_.x(), end.x()), qMax(anchor_.y(), end.y())));
}

QRect CaptureOverlay::selection_pixels() const {
    const double sx = static_cast<double>(screenshot_.width()) / width();
    const double sy = static_cast<double>(screenshot_.height()) / height();
    const int left = qRound(selection_.left() * sx);
    const int top = qRound(selection_.top() * sy);
    const int right = qRound((selection_.right() + 1) * sx);
    const int bottom = qRound((selection_.bottom() + 1) * sy);
    return QRect(left, top, right - left, bottom - top);
}

void CaptureOverlay::show_selection_actions() {
    const auto &source = annotated_screenshot_.isNull() ? screenshot_ : annotated_screenshot_;
    auto image = source.copy(selection_pixels());
    image.setDevicePixelRatio(1);
    const QRect desktop_area(mapToGlobal(selection_.topLeft()), selection_.size());
    if (!panel_) {
        panel_ = new CapturePanel(std::move(image), desktop_area, this);
        connect(panel_, &CapturePanel::dismissed, this, &QWidget::close);
        connect(panel_, &CapturePanel::annotation_requested, this, &CaptureOverlay::annotate_selection);
        connect(panel_, &CapturePanel::task_requested, this, [this](DesktopTask task) {
            emit task_requested(task, panel_->image());
        });
    } else {
        panel_->set_capture(std::move(image), desktop_area);
    }
    panel_->show();
}

void CaptureOverlay::annotate_selection() {
    if (annotation_ || panel_->image().isNull()) {
        return;
    }
    panel_->hide();
    annotation_ = open_capture_annotation(*this, selection_, panel_->image(), [this](QImage image) {
        annotation_ = nullptr;
        if (!image.isNull()) {
            if (annotated_screenshot_.isNull()) {
                annotated_screenshot_ = screenshot_;
                annotated_screenshot_.setDevicePixelRatio(1);
            }
            QPainter painter(&annotated_screenshot_);
            painter.setCompositionMode(QPainter::CompositionMode_Source);
            painter.drawImage(selection_pixels().topLeft(), image);
        }
        show_selection_actions();
        setFocus();
        update();
    });
    update();
}
