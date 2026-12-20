#include "capture_overlay.h"

#include "capture_color_picker.h"
#include "capture_panel.h"
#include "desktop_theme.h"
#include "image_windows.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QCloseEvent>
#include <QCursor>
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

bool move_pointer_one_pixel(int key) {
    QPoint step;
    switch (key) {
    case Qt::Key_Left:  step = {-1, 0}; break;
    case Qt::Key_Right: step = {1, 0}; break;
    case Qt::Key_Up:    step = {0, -1}; break;
    case Qt::Key_Down:  step = {0, 1}; break;
    default: return false;
    }

    POINT position{};
    if (GetPhysicalCursorPos(&position)) {
        position.x += step.x();
        position.y += step.y();
        // Avoid jumping across gaps between monitors.
        if (MonitorFromPoint(position, MONITOR_DEFAULTTONULL)) {
            SetPhysicalCursorPos(position.x, position.y);
        }
    }
    return true;
}

} // namespace

CaptureOverlay::CaptureOverlay(QScreen &screen, QImage screenshot, CaptureColorFormat color_format,
                               const QList<QRect> &window_frames)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      screenshot_(std::move(screenshot)), window_frames_(window_frames),
      color_picker_(new CaptureColorPicker(color_format, this)) {
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, [this] { update(); });
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("AkOCR 截屏"));
    setScreen(&screen);
    setGeometry(screen.geometry());
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
}

void CaptureOverlay::clear_selection() {
    color_picker_->hide();
    if (annotation_) {
        annotation_->close();
        annotation_ = nullptr;
    }
    if (panel_) {
        panel_->hide();
    }
    selection_ = {};
    window_preview_pixels_ = {};
    window_selection_pixels_ = {};
    previous_selection_ = {};
    annotated_screenshot_ = {};
    drag_ = Drag::none;
    setCursor(Qt::CrossCursor);
    update();
}

bool CaptureOverlay::copy_color() const {
    if (!color_picker_->isVisible()) {
        return false;
    }
    color_picker_->copy_color();
    return true;
}

bool CaptureOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == panel_ && event->type() == QEvent::Enter) {
        color_picker_->hide();
    }
    return QWidget::eventFilter(watched, event);
}

void CaptureOverlay::closeEvent(QCloseEvent *event) {
    QWidget::closeEvent(event);
    emit dismissed();
}

void CaptureOverlay::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    const auto position = mapFromGlobal(QCursor::pos());
    update_window_preview(position);
    update_color_picker(position);
}

void CaptureOverlay::enterEvent(QEnterEvent *event) {
    update_window_preview(event->position());
    update_color_picker(event->position());
}

void CaptureOverlay::leaveEvent(QEvent *) {
    color_picker_->hide();
    if (drag_ == Drag::none && !window_preview_pixels_.isEmpty()) {
        window_preview_pixels_ = {};
        update();
    }
}

void CaptureOverlay::paintEvent(QPaintEvent *) {
    const auto colors = DesktopTheme::instance().colors(*this);
    QPainter painter(this);
    painter.drawImage(rect(), screenshot_);
    if (!annotated_screenshot_.isNull()) {
        painter.setClipRect(selection_);
        painter.drawImage(rect(), annotated_screenshot_);
    }
    const QRect highlighted = selection_.isEmpty() ? logical_area(window_preview_pixels_) : selection_;
    QRegion shade(rect());
    shade -= highlighted;
    painter.setClipRegion(shade);
    painter.fillRect(rect(), QColor(10, 16, 24, 112));
    painter.setClipping(false);
    if (!highlighted.isEmpty() && !annotation_) {
        painter.setPen(QPen(colors.accent, 2));
        painter.drawRect(highlighted.adjusted(0, 0, -1, -1));
        if (!selection_.isEmpty() && drag_ != Drag::select) {
            painter.setPen(colors.accent);
            painter.setBrush(colors.handle_fill);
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
    } else if (event->key() == Qt::Key_C && event->modifiers() == Qt::NoModifier && !annotation_) {
        if (!copy_color()) {
            emit color_copy_requested();
        }
        event->accept();
    } else if (!annotation_ && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier &&
               move_pointer_one_pixel(event->key())) {
        event->accept();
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
        update_window_preview(event->position());
        drag_ = window_preview_pixels_.isEmpty() ? Drag::select : Drag::window;
        selection_ = {};
    }
    if (panel_) {
        panel_->hide();
    }
    setFocus();
    update_color_picker(event->position());
    update();
}

void CaptureOverlay::mouseMoveEvent(QMouseEvent *event) {
    const auto position = event->position().toPoint();
    if (drag_ != Drag::none) {
        update_selection(position);
        update();
    } else {
        update_window_preview(event->position());
        update_cursor(position);
    }
    update_color_picker(event->position());
}

void CaptureOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (drag_ == Drag::none || event->button() != Qt::LeftButton) {
        return;
    }
    const auto position = event->position().toPoint();
    update_selection(position);
    const bool clicked_window = drag_ == Drag::window;
    const bool new_selection = clicked_window || drag_ == Drag::select;
    if (clicked_window) {
        selection_ = logical_area(window_preview_pixels_);
    }
    drag_ = Drag::none;
    if (selection_.width() < minimum_size || selection_.height() < minimum_size) {
        selection_ = previous_selection_;
    } else if (new_selection) {
        window_selection_pixels_ = clicked_window ? window_preview_pixels_ : QRect{};
        annotated_screenshot_ = {};
    } else if (selection_ != previous_selection_) {
        window_selection_pixels_ = {};
    }
    window_preview_pixels_ = {};
    update_window_preview(event->position());
    if (!selection_.isEmpty()) {
        show_selection_actions();
    }
    update_cursor(position);
    update_color_picker(event->position());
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
    if (drag_ == Drag::window) {
        if (delta.manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        drag_ = Drag::select;
        window_preview_pixels_ = {};
    }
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

void CaptureOverlay::update_window_preview(const QPointF &position) {
    if (drag_ != Drag::none || !selection_.isEmpty()) {
        return;
    }
    QRect preview;
    if (!window_frames_.isEmpty() && !screenshot_.isNull() && QRectF(rect()).contains(position)) {
        const auto origin = screen()->geometry().topLeft();
        const auto mapped = capture_pixel(position);
        const QPoint pixel(qBound(0, mapped.x(), screenshot_.width() - 1),
                           qBound(0, mapped.y(), screenshot_.height() - 1));
        for (const auto &frame : window_frames_) {
            if (frame.contains(origin + pixel)) {
                const auto candidate = frame.translated(-origin).intersected(screenshot_.rect());
                const auto area = logical_area(candidate);
                if (area.width() >= minimum_size && area.height() >= minimum_size) {
                    preview = candidate;
                    break;
                }
            }
        }
    }
    if (preview != window_preview_pixels_) {
        window_preview_pixels_ = preview;
        update();
    }
}

QRect CaptureOverlay::logical_area(const QRect &pixels) const {
    if (pixels.isEmpty()) {
        return {};
    }
    const double sx = static_cast<double>(width()) / screenshot_.width();
    const double sy = static_cast<double>(height()) / screenshot_.height();
    return QRectF(pixels.x() * sx, pixels.y() * sy, pixels.width() * sx, pixels.height() * sy).toAlignedRect();
}

QPoint CaptureOverlay::capture_pixel(const QPointF &position) const {
    const double sx = static_cast<double>(screenshot_.width()) / width();
    const double sy = static_cast<double>(screenshot_.height()) / height();
    return {qRound(position.x() * sx), qRound(position.y() * sy)};
}

QRect CaptureOverlay::selection_pixels() const {
    // A window frame can start between logical pixels on a scaled screen.
    if (!window_selection_pixels_.isEmpty() && selection_ == logical_area(window_selection_pixels_)) {
        return window_selection_pixels_;
    }
    const auto start = capture_pixel(selection_.topLeft());
    const auto end = capture_pixel(selection_.bottomRight() + QPoint(1, 1));
    return QRect(start, QSize(end.x() - start.x(), end.y() - start.y()));
}

void CaptureOverlay::update_color_picker(const QPointF &position) {
    if (annotation_ || screenshot_.isNull() || !QRectF(rect()).contains(position)) {
        color_picker_->hide();
        return;
    }
    const auto mapped = capture_pixel(position);
    const QPoint pixel(qBound(0, mapped.x(), screenshot_.width() - 1),
                       qBound(0, mapped.y(), screenshot_.height() - 1));
    // Windows Qt screen origins use virtual desktop pixel coordinates even under mixed scaling.
    const auto coordinates = selection_.isEmpty() ? screen()->geometry().topLeft() + pixel
                                                  : pixel - selection_pixels().topLeft();
    const auto size = CaptureColorPicker::sample_size();
    const QRect area(pixel - QPoint(size.width() / 2, size.height() / 2), size);
    auto sample = screenshot_.copy(area);
    sample.setDevicePixelRatio(1);
    if (!annotated_screenshot_.isNull()) {
        const auto marked = area.intersected(selection_pixels());
        if (!marked.isEmpty()) {
            QPainter painter(&sample);
            painter.drawImage(marked.topLeft() - area.topLeft(), annotated_screenshot_, marked);
        }
    }
    color_picker_->show_sample(std::move(sample), coordinates, position.toPoint(),
                              panel_ && panel_->isVisible() ? panel_->geometry() : QRect{});
}

void CaptureOverlay::show_selection_actions() {
    const auto &source = annotated_screenshot_.isNull() ? screenshot_ : annotated_screenshot_;
    auto image = source.copy(selection_pixels());
    image.setDevicePixelRatio(1);
    const QRect desktop_area(mapToGlobal(selection_.topLeft()), selection_.size());
    if (!panel_) {
        panel_ = new CapturePanel(std::move(image), desktop_area, this);
        panel_->installEventFilter(this);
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
    color_picker_->hide();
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
        update_color_picker(mapFromGlobal(QCursor::pos()));
        update();
    });
    update();
}
