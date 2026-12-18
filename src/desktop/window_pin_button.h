#pragma once

#include <QToolButton>
#include <QTimer>

class WindowPinButton final : public QToolButton {
public:
    explicit WindowPinButton(QWidget &window);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void move_to_title_bar();

    QWidget &owner_;
    QTimer update_position_;
};
