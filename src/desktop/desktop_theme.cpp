#include "desktop_theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleHints>
#include <QWidget>

#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
#include <QStyle>
#endif

DesktopTheme &DesktopTheme::instance() {
    static auto *theme = new DesktopTheme;
    return *theme;
}

DesktopTheme::DesktopTheme() : QObject(qApp) {
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &DesktopTheme::changed);
}

void DesktopTheme::apply(Qt::ColorScheme scheme) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QGuiApplication::styleHints()->setColorScheme(scheme);
#else
    // Older Qt versions can follow the system but cannot override its color scheme.
    if (scheme == override_) {
        return;
    }
    const auto previous = override_;
    override_ = scheme;
    if (scheme == Qt::ColorScheme::Unknown) {
        QApplication::setStyle(system_style_);
        QApplication::setPalette(QPalette());
    } else {
        if (previous == Qt::ColorScheme::Unknown) {
            system_style_ = QApplication::style()->objectName();
            QApplication::setStyle(QStringLiteral("Fusion"));
        }
        const bool dark = scheme == Qt::ColorScheme::Dark;
        const QColor window(dark ? "#222b3e" : "#f7f8fc");
        const QColor text(dark ? "#e7ebf6" : "#26334e");
        const QColor disabled(dark ? "#858fac" : "#7b849a");
        QPalette palette(QColor(dark ? "#313d55" : "#eef2fb"), window);
        palette.setColor(QPalette::Base, QColor(dark ? "#1b2232" : "#fcfcff"));
        palette.setColor(QPalette::AlternateBase, window);
        palette.setColor(QPalette::ToolTipBase, window);
        palette.setColor(QPalette::ToolTipText, text);
        palette.setColor(QPalette::Highlight, QColor("#4d5fc3"));
        palette.setColor(QPalette::HighlightedText, Qt::white);
        for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
            palette.setColor(role, text);
            palette.setColor(QPalette::Disabled, role, disabled);
        }
        QApplication::setPalette(palette);
    }
    emit changed();
#endif
}

bool DesktopTheme::uses_dark_colors(const QWidget &widget) const {
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    if (override_ != Qt::ColorScheme::Unknown) {
        return override_ == Qt::ColorScheme::Dark;
    }
#endif
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark ||
           (scheme == Qt::ColorScheme::Unknown && widget.palette().color(QPalette::Window).lightness() < 128);
}

DesktopThemeColors DesktopTheme::colors(const QWidget &widget) const {
    const bool dark = uses_dark_colors(widget);
    return {
        QColor(dark ? "#252e44" : "#fcfcff"),
        QColor(dark ? "#46526d" : "#d9e1ee"),
        QColor(dark ? "#1b2232" : "#eaf0f8"),
        QColor(dark ? "#242e43" : "#eaf0f8"),
        QColor(dark ? "#e7ebf6" : "#26334e"),
        QColor(dark ? "#aebbd3" : "#566582"),
        QColor(dark ? "#c4cdff" : "#4254b2"),
        QColor(dark ? "#343f6c" : "#e8ecff"),
        QColor(dark ? "#1b2232" : "#ffffff"),
        QColor(dark ? "#35435a" : "#eef2f8")
    };
}
