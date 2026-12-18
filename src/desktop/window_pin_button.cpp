#include "window_pin_button.h"

#include <QtCore/qt_windows.h>
#include <dwmapi.h>

#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>

WindowPinButton::WindowPinButton(QWidget &window) : QToolButton(&window), owner_(window) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setObjectName("windowPinButton");
    setAccessibleName(tr("窗口置顶"));
    setToolTip(tr("窗口置顶"));
    setCheckable(true);
    setFocusPolicy(Qt::NoFocus);
    update_position_.setSingleShot(true);
    connect(&update_position_, &QTimer::timeout, this, &WindowPinButton::move_to_title_bar);
    window.installEventFilter(this);
    connect(this, &QToolButton::toggled, &window, [this, &window](bool pinned) {
        // Update the native window order without hiding or moving the Qt window.
        if (!SetWindowPos(reinterpret_cast<HWND>(window.winId()), pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                          0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
            const QSignalBlocker blocked(this);
            setChecked(!pinned);
            return;
        }
        setToolTip(pinned ? tr("取消窗口置顶") : tr("窗口置顶"));
    });
}

bool WindowPinButton::eventFilter(QObject *object, QEvent *event) {
    if (object == &owner_) {
        switch (event->type()) {
        case QEvent::Hide:
            update_position_.stop();
            hide();
            break;
        case QEvent::Move:
        case QEvent::Resize:
            if (isVisible()) {
                move_to_title_bar();
            }
            update_position_.start();
            break;
        case QEvent::Show:
        case QEvent::WindowStateChange:
        case QEvent::WinIdChange:
        case QEvent::WindowActivate:
        case QEvent::WindowDeactivate:
            update_position_.start();
            break;
        default:
            break;
        }
    }
    return QToolButton::eventFilter(object, event);
}

void WindowPinButton::move_to_title_bar() {
    if (!owner_.isVisible() || owner_.isMinimized() || owner_.isFullScreen()) {
        hide();
        return;
    }
    const auto window = reinterpret_cast<HWND>(owner_.winId());
    if (!IsWindow(window)) {
        return;
    }
    RECT frame{};
    RECT caption_buttons{};
    if (!GetWindowRect(window, &frame) ||
        FAILED(DwmGetWindowAttribute(window, DWMWA_CAPTION_BUTTON_BOUNDS, &caption_buttons, sizeof(caption_buttons)))) {
        hide();
        return;
    }
    const int dpi = GetDpiForWindow(window);
    const int width = MulDiv(36, dpi, USER_DEFAULT_SCREEN_DPI);
    const int x = frame.left + caption_buttons.left - width;
    const int y = frame.top + caption_buttons.top;
    const int height = caption_buttons.bottom - caption_buttons.top;
    if (height <= 0 || width <= 0 || x < frame.left + MulDiv(100, dpi, USER_DEFAULT_SCREEN_DPI)) {
        hide();
        return;
    }
    // The owned tool window sits over the native caption and follows its owner's z-order.
    const auto button = reinterpret_cast<HWND>(winId());
    const UINT flags = SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOZORDER;
    SetWindowPos(button, nullptr, x, y, width, height, flags);
    if (!isVisible()) {
        show();
        SetWindowPos(button, nullptr, x, y, width, height, flags);
    }
    update();
}

void WindowPinButton::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    // Leave the system caption visible while keeping the full button area clickable.
    painter.fillRect(rect(), underMouse() ? QColor(127, 127, 127, 45) : QColor(0, 0, 0, 1));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(width() / 2.0, height() / 2.0);
    if (!isChecked()) {
        painter.rotate(35.0);
    }
    const auto color = palette().color(isChecked() ? QPalette::Highlight : QPalette::WindowText);
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(isChecked() ? color : Qt::transparent);
    QPainterPath head;
    head.moveTo(-4, -6);
    head.lineTo(4, -6);
    head.lineTo(2.5, -4.5);
    head.lineTo(2.5, -1);
    head.lineTo(4.5, 1.5);
    head.lineTo(-4.5, 1.5);
    head.lineTo(-2.5, -1);
    head.lineTo(-2.5, -4.5);
    head.closeSubpath();
    painter.drawPath(head);
    painter.drawLine(QPointF(0, 1.5), QPointF(0, 6));
}
