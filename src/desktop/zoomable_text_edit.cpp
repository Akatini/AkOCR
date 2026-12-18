#include "zoomable_text_edit.h"

#include <QFontInfo>
#include <QWheelEvent>

#include <cmath>

ZoomableTextEdit::ZoomableTextEdit(const QString &text, QWidget *parent, Qt::KeyboardModifier zoom_modifier)
    : QPlainTextEdit(text, parent), zoom_modifier_(zoom_modifier) {}

void ZoomableTextEdit::wheelEvent(QWheelEvent *event) {
    const auto modifiers = event->modifiers();
    const bool zoom = zoom_modifier_ == Qt::NoModifier || modifiers.testFlag(zoom_modifier_);
    const int angle = event->angleDelta().y();
    const double steps = angle != 0 ? angle / 120.0 : event->pixelDelta().y() / 40.0;
    if (!zoom || steps == 0.0 || modifiers.testFlag(Qt::ShiftModifier)) {
        QPlainTextEdit::wheelEvent(event);
        return;
    }

    event->accept();
    wheel_steps_ += steps;
    const auto whole_steps = std::trunc(wheel_steps_);
    wheel_steps_ -= whole_steps;
    if (whole_steps != 0.0) {
        auto text_font = document()->defaultFont();
        const double size = text_font.pointSizeF() > 0 ? text_font.pointSizeF() : QFontInfo(text_font).pointSizeF();
        text_font.setPointSizeF(qBound(6.0, size + whole_steps, 48.0));
        setFont(text_font);
    }
}
