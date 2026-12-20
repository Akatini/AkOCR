#pragma once

#include <QObject>

class QWidget;

class DesktopTheme final : public QObject {
    Q_OBJECT

public:
    static DesktopTheme &instance();
    void apply(Qt::ColorScheme scheme);
    bool uses_dark_colors(const QWidget &widget) const;

signals:
    void changed();

private:
    DesktopTheme();

#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    Qt::ColorScheme override_ = Qt::ColorScheme::Unknown;
    QString system_style_;
#endif
};
