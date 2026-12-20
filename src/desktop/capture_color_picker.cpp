#include "capture_color_picker.h"

#include "desktop_settings.h"
#include "desktop_theme.h"

#include <QApplication>
#include <QClipboard>
#include <QFont>
#include <QLabel>
#include <QPainter>
#include <QVBoxLayout>

#include <utility>

namespace {

constexpr int cell_size = 12;
const QRect preview(8, 8, 13 * cell_size, 7 * cell_size);

} // namespace

QSize CaptureColorPicker::sample_size() {
    return preview.size() / cell_size;
}

CaptureColorPicker::CaptureColorPicker(CaptureColorFormat format, QWidget *parent)
    : QWidget(parent), format_(format), coordinates_label_(new QLabel(this)), color_label_(new QLabel(this)) {
    setObjectName("captureColorPicker");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFixedSize(172, 157);
    coordinates_label_->setObjectName("capturePickerCoordinates");
    color_label_->setObjectName("capturePickerColor");
    const QFont numbers(QStringLiteral("Consolas"));
    coordinates_label_->setFont(numbers);
    color_label_->setFont(numbers);
    auto *hint = new QLabel(tr("方向键微调 · C 复制颜色值"), this);
    hint->setObjectName("capturePickerHint");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, preview.bottom() + 5, 8, 6);
    layout->setSpacing(1);
    layout->addWidget(coordinates_label_, 0, Qt::AlignHCenter);
    layout->addWidget(color_label_, 0, Qt::AlignHCenter);
    layout->addWidget(hint, 0, Qt::AlignHCenter);
    apply_appearance();
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, &CaptureColorPicker::apply_appearance);
    hide();
}

void CaptureColorPicker::apply_appearance() {
    const auto colors = DesktopTheme::instance().colors(*this);
    setStyleSheet(QStringLiteral(
        "QLabel { color: %1; background: transparent; font-size: 12px; }"
        "QLabel#capturePickerColor { font-weight: 600; }"
        "QLabel#capturePickerHint { color: %2; font-size: 11px; }"
    ).arg(colors.text.name(), colors.muted.name()));
    update();
}

void CaptureColorPicker::show_sample(QImage magnified, const QPoint &coordinates,
                                     const QPoint &cursor, const QRect &toolbar) {
    magnified_ = std::move(magnified);
    color_ = magnified_.pixelColor(sample_size().width() / 2, sample_size().height() / 2);
    if (format_ == CaptureColorFormat::hsv) {
        color_text_ = QStringLiteral("%1°, %2%, %3%").arg(qMax(0, color_.hsvHue()))
            .arg(qRound(color_.hsvSaturationF() * 100)).arg(qRound(color_.valueF() * 100));
    } else {
        color_text_ = QStringLiteral("%1, %2, %3").arg(color_.red()).arg(color_.green()).arg(color_.blue());
    }
    coordinates_label_->setText(QStringLiteral("(%1, %2)").arg(coordinates.x()).arg(coordinates.y()));
    color_label_->setText((format_ == CaptureColorFormat::hsv ? QStringLiteral("HSV  ") : QStringLiteral("RGB  "))
                          + color_text_);

    constexpr int gap = 18;
    const auto bounds = parentWidget()->rect();
    const int left = cursor.x() - gap - width();
    const int right = cursor.x() + gap;
    const int above = cursor.y() - gap - height();
    const int below = cursor.y() + gap;
    const bool fits_right = right + width() <= bounds.width();
    const bool fits_below = below + height() <= bounds.height();
    const auto clamp = [&](QPoint point) {
        return QPoint(qBound(0, point.x(), qMax(0, bounds.width() - width())),
                      qBound(0, point.y(), qMax(0, bounds.height() - height())));
    };
    const int preferred_x = fits_right ? right : left;
    const int alternate_x = fits_right ? left : right;
    const int preferred_y = fits_below ? below : above;
    const int alternate_y = fits_below ? above : below;
    auto position = clamp({preferred_x, preferred_y});
    if (QRect(position, size()).intersects(toolbar)) {
        for (const QPoint candidate : {QPoint(preferred_x, alternate_y), QPoint(alternate_x, preferred_y),
                                       QPoint(alternate_x, alternate_y),
                                       QPoint(preferred_x, toolbar.top() - height() - 4),
                                       QPoint(preferred_x, toolbar.bottom() + 5)}) {
            const auto adjusted = clamp(candidate);
            const QRect area(adjusted, size());
            if (!area.contains(cursor) && !area.intersects(toolbar)) {
                position = adjusted;
                break;
            }
        }
    }
    move(position);
    show();
    update();
}

void CaptureColorPicker::copy_color() const {
    QApplication::clipboard()->setText(color_text_);
}

void CaptureColorPicker::paintEvent(QPaintEvent *) {
    const auto colors = DesktopTheme::instance().colors(*this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(colors.border);
    painter.setBrush(colors.surface);
    painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 8, 8);

    painter.fillRect(preview, colors.sample_surface);
    painter.drawImage(preview, magnified_);
    const QRect center(preview.topLeft() + QPoint(preview.width() / 2 - cell_size / 2,
                                                  preview.height() / 2 - cell_size / 2),
                       QSize(cell_size, cell_size));
    const QColor crosshair(62, 151, 255, 115);
    painter.fillRect(center.x() + cell_size / 2, preview.top(), 1, preview.height(), crosshair);
    painter.fillRect(preview.left(), center.y() + cell_size / 2, preview.width(), 1, crosshair);
    painter.fillRect(center, color_);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setPen(colors.canvas);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(center.adjusted(0, 0, -1, -1));
    painter.setPen(Qt::white);
    painter.drawRect(center.adjusted(1, 1, -2, -2));
}
