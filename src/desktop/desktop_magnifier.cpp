#include "desktop_magnifier.h"

#include <QtCore/qt_windows.h>
#include <QCursor>
#include <QGuiApplication>
#include <QPainter>
#include <QPixmap>
#include <QScreen>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

constexpr int lens_width = 242;
constexpr int lens_height = 162;
constexpr int lens_border = 5;

QRect native_screen_rect(const QScreen *screen) {
    return {screen->geometry().topLeft(), (QSizeF(screen->geometry().size()) * screen->devicePixelRatio()).toSize()};
}

QScreen *screen_at_native_point(const QPoint &point) {
    for (auto *screen : QGuiApplication::screens()) {
        if (native_screen_rect(screen).contains(point)) {
            return screen;
        }
    }
    return nullptr;
}

} // namespace

DesktopMagnifier::DesktopMagnifier(QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                        Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint) {
    setObjectName(QStringLiteral("desktopMagnifier"));
    setWindowTitle(tr("AkOCR 放大镜"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setFixedSize(lens_width, lens_height);
    refresh_timer_.setInterval(33);
    refresh_timer_.setTimerType(Qt::PreciseTimer);
    connect(&refresh_timer_, &QTimer::timeout, this, &DesktopMagnifier::refresh);
}

void DesktopMagnifier::begin() {
    if (isVisible()) {
        refresh();
        return;
    }
    if (!refresh_frame()) {
        return;
    }
    show();
    refresh_timer_.start();
}

void DesktopMagnifier::end() {
    refresh_timer_.stop();
    if (isVisible()) {
        hide();
    }
    sample_ = {};
    sample_rectangle_ = {};
    sampled_pixel_ = {};
}

void DesktopMagnifier::refresh() {
    if (isVisible()) {
        refresh_frame();
    }
}

bool DesktopMagnifier::refresh_frame() {
    if (QGuiApplication::platformName() != "windows") {
        return false;
    }
    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        return false;
    }
    const QPoint native_cursor(cursor.x, cursor.y);
    auto *screen = screen_at_native_point(native_cursor);
    if (!screen) {
        screen = QGuiApplication::screenAt(QCursor::pos());
    }
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        return false;
    }

    const auto screen_geometry = screen->geometry();
    const auto ratio = screen->devicePixelRatio();
    const QPointF local((native_cursor.x() - screen_geometry.x()) / ratio,
                        (native_cursor.y() - screen_geometry.y()) / ratio);
    const QSize content(lens_width - 2 * lens_border, lens_height - 2 * lens_border);
    const QSize source(std::max(1, content.width() / zoom_factor), std::max(1, content.height() / zoom_factor));
    const int max_left = qMax(0, screen_geometry.width() - source.width());
    const int max_top = qMax(0, screen_geometry.height() - source.height());
    const int left = qBound(0, qRound(local.x() - source.width() / 2.0), max_left);
    const int top = qBound(0, qRound(local.y() - source.height() / 2.0), max_top);
    const QRect grab(left, top, qMin(source.width(), screen_geometry.width()),
                     qMin(source.height(), screen_geometry.height()));
    if (grab.width() < 1 || grab.height() < 1) {
        return false;
    }

    const QPixmap shot = screen->grabWindow(0, grab.x(), grab.y(), grab.width(), grab.height());
    if (shot.isNull()) {
        return false;
    }
    QImage image = shot.toImage();
    if (image.isNull()) {
        return false;
    }
    image.setDevicePixelRatio(1);

    // 光标在取样图里的像素位置：只画准星，不改动截图本身。
    const auto sample_x = int(std::floor((local.x() - grab.x()) * image.width() / grab.width()));
    const auto sample_y = int(std::floor((local.y() - grab.y()) * image.height() / grab.height()));
    sampled_pixel_ = QPoint(qBound(0, sample_x, image.width() - 1), qBound(0, sample_y, image.height() - 1));

    const QRect sample_rect(screen_geometry.topLeft() + grab.topLeft(), grab.size());
    const QPointF cursor_global(screen_geometry.x() + local.x(), screen_geometry.y() + local.y());
    const QRect lens = lens_rectangle(*screen, cursor_global, sample_rect);
    sample_ = std::move(image);
    sample_rectangle_ = sample_rect;
    const QRect content_rect(lens_border, lens_border, content.width(), content.height());
    cursor_center_ = QPointF(
        content_rect.left() + (sampled_pixel_.x() + 0.5) * content_rect.width() / double(sample_.width()),
        content_rect.top() + (sampled_pixel_.y() + 0.5) * content_rect.height() / double(sample_.height()));
    if (geometry() != lens) {
        setGeometry(lens);
    }
    update();
    return true;
}

QRect DesktopMagnifier::lens_rectangle(QScreen &screen, const QPointF &cursor, const QRect &sample) const {
    const QRect available = screen.availableGeometry();
    const int width = lens_width;
    const int height = lens_height;
    const int gap = 14;
    const auto clamp_x = [&](int x) { return qBound(available.left(), x, qMax(available.left(), available.right() - width + 1)); };
    const auto clamp_y = [&](int y) { return qBound(available.top(), y, qMax(available.top(), available.bottom() - height + 1)); };
    const int center_x = qRound(cursor.x());
    const int center_y = qRound(cursor.y());
    const QRect candidates[] = {
        QRect(clamp_x(sample.right() + 1 + gap), clamp_y(center_y - height / 2), width, height),
        QRect(clamp_x(sample.left() - gap - width), clamp_y(center_y - height / 2), width, height),
        QRect(clamp_x(center_x - width / 2), clamp_y(sample.bottom() + 1 + gap), width, height),
        QRect(clamp_x(center_x - width / 2), clamp_y(sample.top() - gap - height), width, height),
    };
    for (const QRect &candidate : candidates) {
        if (available.contains(candidate) && !candidate.intersects(sample)) {
            return candidate;
        }
    }
    // 极小的屏幕或浮动任务栏下无法完全避开取样区，仍把窗口限制在可用区域内。
    return candidates[0];
}

void DesktopMagnifier::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(255, 255, 255, 165), 1));
    painter.setBrush(QColor(24, 31, 49, 244));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);

    const QRect content = rect().adjusted(lens_border, lens_border, -lens_border, -lens_border);
    if (sample_.isNull()) {
        return;
    }
    painter.save();
    painter.setClipRect(content);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(content, sample_);
    painter.setClipping(false);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(255, 255, 255, 64), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(content).adjusted(0.5, 0.5, -0.5, -0.5));

    painter.setPen(QPen(QColor(48, 134, 255, 185), 1));
    painter.drawLine(QPointF(content.left(), cursor_center_.y()), QPointF(content.right() + 1, cursor_center_.y()));
    painter.drawLine(QPointF(cursor_center_.x(), content.top()), QPointF(cursor_center_.x(), content.bottom() + 1));
    const qreal cell_width = qreal(content.width()) / sample_.width();
    const qreal cell_height = qreal(content.height()) / sample_.height();
    painter.setPen(QPen(QColor(255, 255, 255, 230), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(cursor_center_.x() - cell_width / 2, cursor_center_.y() - cell_height / 2,
                            cell_width, cell_height));
    painter.restore();
}
