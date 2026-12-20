#include "desktop_toolbar.h"

#include "desktop_theme.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <initializer_list>

namespace {

constexpr int shadow_margin = 4;
constexpr int padding = 5;
constexpr int spacing = 3;

void paint_icon(QPainter &painter, ToolbarIcon icon) {
    const auto line = [&](std::initializer_list<QPointF> points) {
        painter.drawPolyline(points.begin(), static_cast<int>(points.size()));
    };
    switch (icon) {
    case ToolbarIcon::pen:
        line({{3, 17}, {5, 12}, {14, 3}, {17, 6}, {8, 15}, {3, 17}});
        line({{12, 5}, {15, 8}});
        break;
    case ToolbarIcon::rectangle:
        painter.drawRoundedRect(QRectF(3, 5, 14, 10), 1, 1);
        break;
    case ToolbarIcon::arrow:
        line({{4, 16}, {16, 4}, {10, 4}});
        line({{16, 4}, {16, 10}});
        break;
    case ToolbarIcon::text:
        line({{4, 6}, {4, 4}, {16, 4}, {16, 6}});
        line({{10, 4}, {10, 16}});
        line({{7, 16}, {13, 16}});
        break;
    case ToolbarIcon::eraser:
        line({{3, 12}, {11, 4}, {17, 10}, {11, 16}, {7, 16}, {3, 12}});
        line({{7, 8}, {13, 14}});
        line({{11, 16}, {17, 16}});
        break;
    case ToolbarIcon::copy:
        painter.drawRoundedRect(QRectF(3, 7, 9, 10), 1.5, 1.5);
        line({{7, 4}, {16, 4}, {16, 13}, {14, 13}});
        break;
    case ToolbarIcon::pin:
        line({{6, 3}, {14, 3}, {13, 6}, {13, 10}, {15, 12}, {15, 13},
              {5, 13}, {5, 12}, {7, 10}, {7, 6}, {6, 3}});
        line({{10, 13}, {10, 18}});
        break;
    case ToolbarIcon::recognize:
        line({{7, 3}, {3, 3}, {3, 7}});
        line({{13, 3}, {17, 3}, {17, 7}});
        line({{3, 13}, {3, 17}, {7, 17}});
        line({{17, 13}, {17, 17}, {13, 17}});
        line({{7, 8}, {13, 8}});
        line({{7, 12}, {12, 12}});
        break;
    case ToolbarIcon::translate:
        line({{2, 6}, {10, 6}});
        line({{6, 3}, {6, 6}});
        line({{9, 6}, {8, 9}, {5, 12}, {2, 13}});
        line({{4, 8}, {6, 11}, {9, 13}});
        line({{10, 17}, {14, 8}, {18, 17}});
        line({{12, 14}, {16, 14}});
        break;
    case ToolbarIcon::image:
        painter.drawRoundedRect(QRectF(3, 4, 14, 12), 1.5, 1.5);
        painter.drawEllipse(QPointF(7, 8), 1, 1);
        line({{3, 14}, {8, 10}, {11, 13}, {14, 10}, {17, 13}});
        break;
    case ToolbarIcon::save:
        line({{10, 3}, {10, 12}, {13, 9}});
        line({{7, 9}, {10, 12}});
        line({{4, 12}, {4, 16}, {16, 16}, {16, 12}});
        break;
    case ToolbarIcon::close:
        line({{5, 5}, {15, 15}});
        line({{15, 5}, {5, 15}});
        break;
    case ToolbarIcon::undo:
    case ToolbarIcon::redo: {
        if (icon == ToolbarIcon::redo) {
            painter.translate(20, 0);
            painter.scale(-1, 1);
        }
        line({{7, 4}, {3, 8}, {7, 12}});
        QPainterPath path(QPointF(3, 8));
        path.lineTo(12, 8);
        path.cubicTo(18, 8, 18, 16, 12, 16);
        path.lineTo(9, 16);
        painter.drawPath(path);
        break;
    }
    case ToolbarIcon::done:
        line({{4, 10}, {8, 14}, {16, 6}});
        break;
    case ToolbarIcon::folder:
        line({{3, 15}, {3, 5}, {8, 5}, {10, 7}, {17, 7}, {17, 15}, {3, 15}});
        break;
    case ToolbarIcon::clipboard:
        painter.drawRoundedRect(QRectF(7, 3, 6, 4), 1, 1);
        line({{5, 5}, {4, 5}, {4, 17}, {16, 17}, {16, 5}, {15, 5}});
        break;
    case ToolbarIcon::settings:
        line({{3, 6}, {7, 6}});
        line({{11, 6}, {17, 6}});
        painter.drawEllipse(QPointF(9, 6), 2, 2);
        line({{3, 14}, {11, 14}});
        line({{15, 14}, {17, 14}});
        painter.drawEllipse(QPointF(13, 14), 2, 2);
        break;
    case ToolbarIcon::trash:
        line({{4, 6}, {16, 6}});
        line({{7, 6}, {7, 4}, {13, 4}, {13, 6}});
        line({{5, 6}, {6, 17}, {14, 17}, {15, 6}});
        break;
    case ToolbarIcon::color:
        painter.setBrush(painter.pen().color());
        painter.drawEllipse(QPointF(10, 10), 5, 5);
        break;
    }
}

QPixmap icon_pixmap(ToolbarIcon icon, const QColor &color) {
    // Use a supersampled pixmap so the same icon stays sharp at fractional display scales.
    QPixmap pixmap(64, 64);
    pixmap.setDevicePixelRatio(4);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(0.8, 0.8);
    painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    paint_icon(painter, icon);
    return pixmap;
}

} // namespace

QIcon desktop_toolbar_icon(ToolbarIcon icon, const QColor &normal, const QColor &disabled, const QColor &checked) {
    QIcon result(icon_pixmap(icon, normal));
    result.addPixmap(icon_pixmap(icon, disabled), QIcon::Disabled);
    if (checked.isValid()) {
        result.addPixmap(icon_pixmap(icon, checked), QIcon::Normal, QIcon::On);
    }
    return result;
}

DesktopToolbar::DesktopToolbar(QWidget *parent, Qt::WindowFlags flags)
    : QWidget(parent, flags), layout_(new QVBoxLayout(this)) {
    if (isWindow()) {
        setAttribute(Qt::WA_TranslucentBackground);
        setUpdatesEnabled(true);
    }
    setCursor(Qt::ArrowCursor);
    const int margin = shadow_margin + padding;
    layout_->setContentsMargins(margin, margin, margin, margin);
    layout_->setSpacing(spacing);
    apply_palette();
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, &DesktopToolbar::apply_palette);
}

QHBoxLayout &DesktopToolbar::add_group() {
    auto *container = new QWidget(this);
    auto *group = new QHBoxLayout(container);
    group->setContentsMargins(0, 0, 0, 0);
    group->setSpacing(spacing);
    auto *controls = new QHBoxLayout;
    controls->setSpacing(spacing);
    auto *divider = new QWidget(container);
    divider->setAttribute(Qt::WA_StyledBackground);
    divider->setProperty("toolbarDivider", true);
    divider->setFixedSize(1, 18);
    group->addWidget(divider, 0, Qt::AlignVCenter);
    group->addLayout(controls);
    divider->hide();
    groups_.append({container, controls, divider});
    auto *row = new QHBoxLayout;
    row->setSpacing(spacing);
    layout_->addLayout(row);
    rows_.append(row);
    rows_.front()->addWidget(container);
    return *controls;
}

QPushButton *DesktopToolbar::add_button(QHBoxLayout &group, ToolbarIcon icon, const QString &label,
                                       bool show_label, bool primary) {
    auto *button = new QPushButton(show_label ? label : QString(), this);
    button->setAccessibleName(label);
    button->setToolTip(label);
    button->setIconSize(QSize(16, 16));
    button->setAutoDefault(false);
    button->setProperty("toolbarPrimary", primary);
    button->setProperty("toolbarIconOnly", !show_label);
    buttons_.append({button, icon, primary});
    group.addWidget(button);
    update_icon(buttons_.back());
    return button;
}

void DesktopToolbar::fit_width(int width) {
    const auto margins = layout_->contentsMargins();
    width -= margins.left() + margins.right();
    // Wrap whole groups together to keep related actions next to one another.
    for (auto *row : rows_) {
        while (row->count() > 0) {
            delete row->takeAt(0);
        }
        row->setAlignment(Qt::AlignRight);
    }
    qsizetype row_index = 0;
    int occupied = 0;
    for (const auto &group : groups_) {
        const auto content = group.controls->sizeHint().width();
        const int gap = 1 + spacing * 2;
        if (occupied > 0 && occupied + gap + content > width) {
            ++row_index;
            occupied = 0;
        }
        group.divider->setVisible(occupied > 0);
        rows_[row_index]->addWidget(group.container);
        occupied += content + (occupied > 0 ? gap : 0);
    }
}

void DesktopToolbar::show_color(QPushButton &button, const QColor &color) {
    QIcon icon(icon_pixmap(ToolbarIcon::color, color));
    icon.addPixmap(icon_pixmap(ToolbarIcon::color, button.palette().color(QPalette::Disabled, QPalette::ButtonText)),
                   QIcon::Disabled);
    button.setIcon(icon);
}

void DesktopToolbar::apply_palette() {
    dark_ = DesktopTheme::instance().uses_dark_colors(*this);
    surface_ = QColor(dark_ ? "#252e44" : "#fcfcff");
    border_ = QColor(dark_ ? "#46526d" : "#d6dded");
    const QString foreground = dark_ ? "#e7ebf6" : "#26334e";
    const QString muted = dark_ ? "#acb7cf" : "#5a6781";
    const QString disabled = dark_ ? "#858fac" : "#7b849a";
    const QString hover = dark_ ? "#353f58" : "#eef2fb";
    const QString selected = dark_ ? "#343f6c" : "#e8ecff";
    const QString accent = dark_ ? "#c4cdff" : "#4959ba";
    const QString primary = dark_ ? "#abb7ff" : "#4d5fc3";
    const QString on_primary = dark_ ? "#1d285d" : "#ffffff";
    const QString input = dark_ ? "#1b2232" : "#f9fafc";
    const QString ring = dark_ ? "#91a1ff" : "#6576e5";
    setStyleSheet(QStringLiteral(
        "QWidget[toolbarDivider=true] { background: %1; }"
        "QLabel { color: %2; }"
        "QPushButton { min-height: 29px; padding: 0 6px; color: %3;"
        " background: transparent; border: 1px solid transparent; border-radius: 5px; }"
        "QPushButton[toolbarIconOnly=true] { padding: 0; min-width: 27px; max-width: 27px; }"
        "QPushButton:hover { background: %4; }"
        "QPushButton:checked, QPushButton:pressed { background: %5; color: %6; }"
        "QPushButton:disabled { color: %7; background: transparent; }"
        "QPushButton[toolbarPrimary=true] { background: %8; color: %9; font-weight: 600; }"
        "QPushButton[toolbarPrimary=true]:hover { border-color: %11; }"
        "QPushButton:focus, QComboBox:focus, QSpinBox:focus { border-color: %11; }"
        "QComboBox, QSpinBox { min-height: 25px; padding: 0 4px; color: %3;"
        " background: %10; border: 1px solid %1; border-radius: 5px; }"
        "QSlider::groove:horizontal { height: 3px; border-radius: 1px; background: %1; }"
        "QSlider::handle:horizontal { width: 11px; margin: -4px 0; border-radius: 5px; background: %11; }"
    ).arg(border_.name(), muted, foreground, hover, selected, accent, disabled, primary, on_primary, input, ring));
    for (const auto &entry : buttons_) {
        update_icon(entry);
    }
    update();
}

void DesktopToolbar::update_icon(const Button &button) const {
    if (button.icon == ToolbarIcon::color) {
        return;
    }
    const QColor foreground(dark_ ? "#e7ebf6" : "#26334e");
    const QColor on_primary(dark_ ? "#1d285d" : "#ffffff");
    button.widget->setIcon(desktop_toolbar_icon(button.icon, button.primary ? on_primary : foreground,
                                               QColor(dark_ ? "#858fac" : "#7b849a"),
                                               QColor(dark_ ? "#c4cdff" : "#4959ba")));
}

void DesktopToolbar::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto panel = QRectF(rect()).adjusted(shadow_margin, shadow_margin, -shadow_margin, -shadow_margin);
    painter.setPen(Qt::NoPen);
    for (int blur = shadow_margin; blur > 0; --blur) {
        painter.setBrush(QColor(15, 22, 43, dark_ ? 24 : 12));
        painter.drawRoundedRect(panel.adjusted(-blur, 1 - blur, blur, blur), 8 + blur, 8 + blur);
    }
    painter.setPen(QPen(border_, 1));
    painter.setBrush(surface_);
    painter.drawRoundedRect(panel.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
}
