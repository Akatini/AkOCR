#pragma once

#include <QPlainTextEdit>

class ZoomableTextEdit final : public QPlainTextEdit {
public:
    using QPlainTextEdit::QPlainTextEdit;

private:
    void wheelEvent(QWheelEvent *event) override;

    double wheel_steps_ = 0;
};
