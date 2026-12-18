#include "window_pin_button.h"

#include <QtCore/qt_windows.h>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>

WindowPinButton::WindowPinButton(QWidget &window) : QToolButton(&window) {
    setObjectName("windowPinButton");
    setAccessibleName(tr("窗口置顶"));
    setToolTip(tr("窗口置顶"));
    setCheckable(true);
    setAutoRaise(true);
    setFocusPolicy(Qt::StrongFocus);
    setFixedSize(28, 28);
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

void WindowPinButton::paintEvent(QPaintEvent *event) {
    QToolButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(width() / 2.0, height() / 2.0);
    if (!isChecked()) {
        painter.rotate(35.0);
    }
    const auto color = palette().color(isChecked() ? QPalette::Highlight : QPalette::ButtonText);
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
