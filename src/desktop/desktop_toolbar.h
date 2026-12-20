#pragma once

#include <QIcon>
#include <QList>
#include <QWidget>

class QHBoxLayout;
class QPushButton;
class QVBoxLayout;

enum class ToolbarIcon {
    pen, rectangle, arrow, text, eraser, copy, pin, recognize, translate, image, save, close, undo, redo, done, color, folder, clipboard
};

bool desktop_uses_dark_colors(const QWidget &widget);
QIcon desktop_toolbar_icon(ToolbarIcon icon, const QColor &normal, const QColor &disabled, const QColor &checked = {});

class DesktopToolbar : public QWidget {
public:
    explicit DesktopToolbar(QWidget *parent, Qt::WindowFlags flags = {});

    QHBoxLayout &add_group();
    QPushButton *add_button(QHBoxLayout &group, ToolbarIcon icon, const QString &label,
                            bool show_label = false, bool primary = false);
    void fit_width(int width);
    static void show_color(QPushButton &button, const QColor &color);

private:
    struct Group {
        QWidget *container;
        QHBoxLayout *controls;
        QWidget *divider;
    };

    struct Button {
        QPushButton *widget;
        ToolbarIcon icon;
        bool primary;
    };

    void paintEvent(QPaintEvent *event) override;
    void apply_palette();
    void update_icon(const Button &button) const;

    QVBoxLayout *layout_;
    QList<QHBoxLayout *> rows_;
    QList<Group> groups_;
    QList<Button> buttons_;
    QColor surface_;
    QColor border_;
    bool dark_ = false;
};
