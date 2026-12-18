#pragma once

#include <QToolButton>

class WindowPinButton final : public QToolButton {
public:
    explicit WindowPinButton(QWidget &window);

protected:
    void paintEvent(QPaintEvent *event) override;
};
