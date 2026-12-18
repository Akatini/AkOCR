#include "capture_overlay.h"

#include "capture_panel.h"
#include "image_windows.h"

#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

#include <utility>

namespace {

constexpr int corner_size = 7;
constexpr int corner_hit_radius = 9;
constexpr int edge_hit_radius = 4;
constexpr int minimum_size = 3;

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

void CaptureOverlay::clear_selection() {
    if (annotation_) {
        annotation_->close();
        annotation_ = nullptr;
    }
    if (panel_) {
        panel_->hide();
    }
    selection_ = {};
    previous_selection_ = {};
    annotated_screenshot_ = {};
    drag_ = Drag::none;
    setCursor(Qt::CrossCursor);
    update();
}

void CaptureOverlay::closeEvent(QCloseEvent *event) {
    QWidget::closeEvent(event);
    emit dismissed();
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
    if (!selection_.isEmpty() && !annotation_) {
        painter.setPen(QPen(QColor("#58a5ff"), 2));
        painter.drawRect(selection_.adjusted(0, 0, -1, -1));
        if (drag_ != Drag::select) {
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
    if (annotation_) {
        return;
    }
    if (event->button() == Qt::RightButton) {
        close();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    emit selection_started();
    const auto position = event->position().toPoint();
    previous_selection_ = selection_;
    anchor_ = position;
    resize_edges_ = resize_edges_at(position);
    update_cursor(position);
    if (resize_edges_) {
        drag_ = Drag::resize;
    } else if (selection_.contains(position)) {
        drag_ = Drag::move;
        setCursor(Qt::ClosedHandCursor);
    } else {
        drag_ = Drag::select;
        selection_ = {};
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

Qt::Edges CaptureOverlay::resize_edges_at(const QPoint &position) const {
    if (selection_.isEmpty()) {
        return {};
    }
    const int left = qAbs(position.x() - selection_.left());
    const int right = qAbs(position.x() - selection_.right());
    const int top = qAbs(position.y() - selection_.top());
    const int bottom = qAbs(position.y() - selection_.bottom());
    const auto horizontal = left <= right ? Qt::LeftEdge : Qt::RightEdge;
    const auto vertical = top <= bottom ? Qt::TopEdge : Qt::BottomEdge;
    const int dx = qMin(left, right);
    const int dy = qMin(top, bottom);
    // Keep a draggable interior even when the selection is smaller than the resize handles.
    const bool inside = selection_.contains(position);
    const int x_radius = inside ? (selection_.width() - 2) / 2 : corner_hit_radius;
    const int y_radius = inside ? (selection_.height() - 2) / 2 : corner_hit_radius;
    if (dx <= qMin(corner_hit_radius, x_radius) && dy <= qMin(corner_hit_radius, y_radius)) {
        return horizontal | vertical;
    }
    if (dx <= qMin(edge_hit_radius, x_radius) && position.y() >= selection_.top() && position.y() <= selection_.bottom()) {
        return horizontal;
    }
    if (dy <= qMin(edge_hit_radius, y_radius) && position.x() >= selection_.left() && position.x() <= selection_.right()) {
        return vertical;
    }
    return {};
}

void CaptureOverlay::update_cursor(const QPoint &position) {
    const auto edges = resize_edges_at(position);
    const bool horizontal = bool(edges & (Qt::LeftEdge | Qt::RightEdge));
    const bool vertical = bool(edges & (Qt::TopEdge | Qt::BottomEdge));
    if (horizontal && vertical) {
        const bool forward_diagonal = edges.testFlag(Qt::TopEdge) == edges.testFlag(Qt::LeftEdge);
        setCursor(forward_diagonal ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
    } else if (horizontal) {
        setCursor(Qt::SizeHorCursor);
    } else if (vertical) {
        setCursor(Qt::SizeVerCursor);
    } else {
        setCursor(selection_.contains(position) ? Qt::OpenHandCursor : Qt::CrossCursor);
    }
}

void CaptureOverlay::update_selection(const QPoint &position) {
    const auto delta = position - anchor_;
    if (drag_ == Drag::move) {
        const auto top_left = previous_selection_.topLeft() + delta;
        selection_ = previous_selection_;
        selection_.moveTo(qBound(0, top_left.x(), width() - selection_.width()),
                          qBound(0, top_left.y(), height() - selection_.height()));
    } else if (drag_ == Drag::resize) {
        selection_ = previous_selection_;
        const int limit = minimum_size - 1;
        if (resize_edges_.testFlag(Qt::LeftEdge)) {
            selection_.setLeft(qBound(0, selection_.left() + delta.x(), selection_.right() - limit));
        } else if (resize_edges_.testFlag(Qt::RightEdge)) {
            selection_.setRight(qBound(selection_.left() + limit, selection_.right() + delta.x(), width() - 1));
        }
        if (resize_edges_.testFlag(Qt::TopEdge)) {
            selection_.setTop(qBound(0, selection_.top() + delta.y(), selection_.bottom() - limit));
        } else if (resize_edges_.testFlag(Qt::BottomEdge)) {
            selection_.setBottom(qBound(selection_.top() + limit, selection_.bottom() + delta.y(), height() - 1));
        }
    } else {
        const QPoint end(qBound(0, position.x(), width() - 1), qBound(0, position.y(), height() - 1));
        selection_ = QRect(anchor_, end).normalized();
    }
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
        connect(panel_, &CapturePanel::saving_changed, this, &CaptureOverlay::saving_changed);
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
