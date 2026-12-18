#pragma once

#include <QPlainTextEdit>

class ZoomableTextEdit final : public QPlainTextEdit {
public:
    explicit ZoomableTextEdit(const QString &text, QWidget *parent,
                              Qt::KeyboardModifier zoom_modifier = Qt::ControlModifier);

private:
    void wheelEvent(QWheelEvent *event) override;

    Qt::KeyboardModifier zoom_modifier_;
    double wheel_steps_ = 0;
};
