#include "image_windows.h"

#include "desktop_settings.h"

#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPathStroker>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>

#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace {

class PinnedImage final : public QWidget {
public:
    PinnedImage(const QImage &image, QPoint position, bool glow)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), image_(image) {
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        setWindowTitle(tr("ak_ocr 贴图"));
        setCursor(Qt::OpenHandCursor);
        const auto *screen = QGuiApplication::screenAt(position);
        const auto area = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
        const auto ratio = screen ? screen->devicePixelRatio() : QGuiApplication::primaryScreen()->devicePixelRatio();
        const int margin = glow ? glow_width : 0;
        const QSize padding(2 * margin, 2 * margin);
        const auto available = (area.size() - padding).expandedTo(QSize(1, 1));
        auto size = (QSizeF(image.size()) / ratio).toSize().expandedTo(QSize(1, 1));
        if (size.width() > available.width() || size.height() > available.height()) {
            size = size.scaled(available, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
        }
        initial_image_size_ = size;
        minimum_zoom_ = qMin(1.0, 24.0 / qMax(size.width(), size.height()));
        maximum_zoom_ = 1.5 * qMin(available.width() / initial_image_size_.width(),
                                    available.height() / initial_image_size_.height());
        setContentsMargins(margin, margin, margin, margin);
        resize(size + padding);
        move(qBound(area.left(), position.x() - margin, qMax(area.left(), area.right() - width() + 1)),
             qBound(area.top(), position.y() - margin, qMax(area.top(), area.bottom() - height() + 1)));
        new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
        new QShortcut(QKeySequence::Copy, this, [this] { QApplication::clipboard()->setImage(image_); });
    }

    void set_glow(bool enabled) {
        const int margin = enabled ? glow_width : 0;
        const auto content = contentsRect();
        if (margin == content.left()) {
            return;
        }
        const auto position = pos() + content.topLeft() - QPoint(margin, margin);
        setContentsMargins(margin, margin, margin, margin);
        resize(content.size() + QSize(2 * margin, 2 * margin));
        move(position);
        update();
    }

private:
    static constexpr int glow_width = 6;

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        const auto content = contentsRect();
        if (content.left() > 0) {
            painter.save();
            painter.setClipRegion(QRegion(rect()).subtracted(QRegion(content)));
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            for (int distance = glow_width; distance > 0; --distance) {
                const int alpha = 8 + 5 * (glow_width - distance);
                painter.setBrush(QColor(94, 172, 255, alpha));
                const auto layer = QRectF(content).adjusted(-distance, -distance, distance, distance);
                painter.drawRoundedRect(layer, distance + 1, distance + 1);
            }
            painter.restore();
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(content, image_);
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            drag_offset_ = event->globalPosition().toPoint() - pos();
            setCursor(Qt::ClosedHandCursor);
        } else if (event->button() == Qt::RightButton) {
            QMenu menu(this);
            menu.addAction(tr("复制"), this, [this] { QApplication::clipboard()->setImage(image_); });
            menu.addAction(tr("保存"), this, [this] { save_desktop_image(*this, image_); });
            menu.addAction(tr("关闭贴图"), this, &QWidget::close);
            menu.exec(event->globalPosition().toPoint());
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (event->buttons().testFlag(Qt::LeftButton)) {
            move(event->globalPosition().toPoint() - drag_offset_);
        }
    }

    void mouseReleaseEvent(QMouseEvent *) override { setCursor(Qt::OpenHandCursor); }

    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            event->accept();
            close();
        } else {
            QWidget::mouseDoubleClickEvent(event);
        }
    }

    void wheelEvent(QWheelEvent *event) override {
        const int pixels = event->pixelDelta().y();
        const double steps = pixels != 0 ? pixels / 40.0 : event->angleDelta().y() / 120.0;
        if (steps == 0.0 || event->buttons().testFlag(Qt::LeftButton)) {
            event->ignore();
            return;
        }

        event->accept();
        zoom_ = qBound(minimum_zoom_, zoom_ * std::pow(1.2, steps), maximum_zoom_);
        const auto image_size = (initial_image_size_ * zoom_).toSize().expandedTo(QSize(1, 1));
        const auto content = contentsRect();
        const auto shift = content.size() - image_size;
        const auto cursor = event->position() - content.topLeft();
        const double x = qBound(0.0, cursor.x() / content.width(), 1.0);
        const double y = qBound(0.0, cursor.y() / content.height(), 1.0);
        const auto position = pos() + QPointF(x * shift.width(), y * shift.height()).toPoint();
        const auto padding = size() - content.size();
        setGeometry(QRect(position, image_size + padding));
    }

    QImage image_;
    QSizeF initial_image_size_;
    double minimum_zoom_ = 1.0;
    double maximum_zoom_ = 1.0;
    double zoom_ = 1.0;
    QPoint drag_offset_;
};

enum class Tool { pen, rectangle, arrow };

constexpr int minimum_line_width = 1;
constexpr int maximum_line_width = 64;
constexpr int default_line_width = 3;

struct Stroke {
    Tool tool;
    QColor color;
    int width;
    QVector<QPointF> points;
};

QPainterPath shape_path(const Stroke &stroke) {
    const auto first = stroke.points.front();
    const auto last = stroke.points.back();
    QPainterPath path;
    if (stroke.tool == Tool::rectangle) {
        path.addRect(QRectF(first, last).normalized());
    } else {
        path.moveTo(first);
        path.lineTo(last);
        const double angle = std::atan2(last.y() - first.y(), last.x() - first.x());
        const double length = std::hypot(last.x() - first.x(), last.y() - first.y());
        const double head = qMin(1.0 + stroke.width * 4.0, length * 0.55);
        for (double wing : {-0.52, 0.52}) {
            path.moveTo(last);
            path.lineTo(last - QPointF(head * std::cos(angle + wing), head * std::sin(angle + wing)));
        }
    }
    return path;
}

void draw_stroke(QPainter &painter, const Stroke &stroke) {
    painter.setPen(QPen(stroke.color, stroke.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (stroke.tool != Tool::pen) {
        painter.drawPath(shape_path(stroke));
    } else if (stroke.points.size() == 1) {
        painter.drawPoint(stroke.points.front());
    } else {
        painter.drawPolyline(stroke.points.constData(), stroke.points.size());
    }
}

class AnnotationCanvas final : public QWidget {
public:
    AnnotationCanvas(const QImage &image, std::function<void(int, bool)> show_width)
        : image_(image), show_width_(std::move(show_width)) {
        setCursor(Qt::CrossCursor);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        refresh_width();
    }

    void set_tool(Tool tool) {
        tool_ = tool;
        select(std::nullopt);
    }
    void set_color(QColor color) { color_ = color; }
    QColor color() const { return color_; }
    void set_width(int width) {
        if (drawing_) {
            strokes_.back().width = width;
            width_ = width;
        } else if (selected_) {
            auto &stroke = strokes_[*selected_];
            if (width != stroke.width) {
                history_.push_back({*selected_, stroke.width});
                stroke.width = width;
            }
        } else {
            width_ = width;
        }
        refresh_width();
        update();
    }
    void undo() {
        if (history_.empty() || press_position_) {
            return;
        }
        const auto action = history_.back();
        history_.pop_back();
        if (action.previous_width) {
            strokes_[action.stroke].width = *action.previous_width;
            selected_ = action.stroke;
        } else {
            strokes_.pop_back();
            if (selected_ == action.stroke) {
                selected_.reset();
            }
        }
        wheel_steps_ = 0.0;
        refresh_width();
        update();
    }
    QImage rendered() const {
        auto output = image_.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&output);
        painter.setRenderHint(QPainter::Antialiasing);
        for (const auto &stroke : strokes_) {
            draw_stroke(painter, stroke);
        }
        return output;
    }

private:
    struct UndoAction {
        std::size_t stroke;
        std::optional<int> previous_width;
    };

    int current_width() const {
        if (drawing_) {
            return strokes_.back().width;
        }
        return selected_ ? strokes_[*selected_].width : width_;
    }

    void refresh_width() const { show_width_(current_width(), selected_.has_value()); }

    void select(std::optional<std::size_t> index) {
        if (selected_ != index) {
            selected_ = index;
            wheel_steps_ = 0.0;
            refresh_width();
            update();
        }
    }

    QRectF content() const {
        const auto size = image_.size().scaled(rect().size(), Qt::KeepAspectRatio);
        return QRectF(QPointF((width() - size.width()) / 2.0, (height() - size.height()) / 2.0), size);
    }
    QPointF to_image(QPointF point) const {
        const auto area = content();
        return {qBound(0.0, (point.x() - area.x()) * image_.width() / area.width(), image_.width() - 1.0),
                qBound(0.0, (point.y() - area.y()) * image_.height() / area.height(), image_.height() - 1.0)};
    }
    double image_pixels_per_view_pixel() const {
        return image_.width() / qMax(1.0, content().width());
    }

    std::optional<std::size_t> shape_at(QPointF position) const {
        if (!content().contains(position)) {
            return std::nullopt;
        }
        const auto point = to_image(position);
        const auto margin = 10.0 * image_pixels_per_view_pixel();
        for (std::size_t count = strokes_.size(); count > 0; --count) {
            const auto index = count - 1;
            const auto &stroke = strokes_[index];
            if (stroke.tool == Tool::pen) {
                continue;
            }
            QPainterPathStroker hit;
            hit.setWidth(stroke.width + margin);
            hit.setCapStyle(Qt::RoundCap);
            hit.setJoinStyle(Qt::RoundJoin);
            if (hit.createStroke(shape_path(stroke)).contains(point)) {
                return index;
            }
        }
        return std::nullopt;
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#eaf0f7"));
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto area = content();
        painter.drawImage(area, image_);
        painter.setClipRect(area);
        painter.translate(area.topLeft());
        painter.scale(area.width() / image_.width(), area.height() / image_.height());
        for (std::size_t index = 0; index < strokes_.size(); ++index) {
            const auto &stroke = strokes_[index];
            if (selected_ == index) {
                painter.setPen(QPen(QColor(96, 173, 255, 180), stroke.width + 5.0 * image_pixels_per_view_pixel(),
                                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(shape_path(stroke));
            }
            draw_stroke(painter, stroke);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && content().contains(event->position())) {
            press_position_ = event->position();
            if (const auto hit = shape_at(*press_position_)) {
                select(hit);
            }
        }
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!press_position_) {
            return;
        }
        if (!drawing_) {
            if (selected_ && (event->position() - *press_position_).manhattanLength() < 3.0) {
                return;
            }
            begin_stroke();
        }
        const auto point = to_image(event->position());
        auto &stroke = strokes_.back();
        if (stroke.points.back() != point) {
            if (stroke.tool == Tool::pen || stroke.points.size() == 1) {
                stroke.points.push_back(point);
            } else {
                stroke.points.back() = point;
            }
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || !press_position_) {
            return;
        }
        if (drawing_ || event->position() != *press_position_ || (!selected_ && tool_ == Tool::pen)) {
            mouseMoveEvent(event);
        }
        press_position_.reset();
        if (!std::exchange(drawing_, false)) {
            select(shape_at(event->position()));
            return;
        }
        const auto &stroke = strokes_.back();
        if (stroke.tool != Tool::pen && stroke.points.front() == stroke.points.back()) {
            strokes_.pop_back();
        } else {
            const auto index = strokes_.size() - 1;
            history_.push_back({index, std::nullopt});
            if (stroke.tool != Tool::pen) {
                select(index);
            }
        }
        refresh_width();
        update();
    }

    void wheelEvent(QWheelEvent *event) override {
        const int angle = event->angleDelta().y();
        const double steps = angle != 0 ? angle / 120.0 : event->pixelDelta().y() / 40.0;
        if (steps == 0.0) {
            event->ignore();
            return;
        }
        if (!press_position_) {
            if (const auto hovered = shape_at(event->position())) {
                select(hovered);
            }
        }
        event->accept();
        wheel_steps_ += steps;
        const double complete = std::trunc(wheel_steps_);
        wheel_steps_ -= complete;
        if (complete != 0.0) {
            const auto width = qBound(double(minimum_line_width), current_width() + complete, double(maximum_line_width));
            set_width(static_cast<int>(width));
        }
    }

    void begin_stroke() {
        selected_.reset();
        wheel_steps_ = 0.0;
        drawing_ = true;
        strokes_.push_back({tool_, color_, width_, {to_image(*press_position_)}});
        refresh_width();
    }

    QImage image_;
    std::function<void(int, bool)> show_width_;
    std::vector<Stroke> strokes_;
    std::vector<UndoAction> history_;
    std::optional<std::size_t> selected_;
    std::optional<QPointF> press_position_;
    Tool tool_ = Tool::pen;
    QColor color_{"#e14346"};
    int width_ = default_line_width;
    double wheel_steps_ = 0.0;
    bool drawing_ = false;
};

} // namespace

ImagePreview::ImagePreview(const QImage &image, QWidget *parent) : QWidget(parent), image_(image) {
    setAccessibleName(tr("图片预览"));
}

void ImagePreview::set_image(QImage image) {
    image_ = std::move(image);
    update();
}

void ImagePreview::link_view(ImagePreview &other) {
    Q_ASSERT(&other != this);
    if (linked_) {
        linked_->linked_.clear();
        linked_->update();
    }
    if (other.linked_) {
        other.linked_->linked_.clear();
        other.linked_->update();
    }
    linked_ = &other;
    other.linked_ = this;
    other.zoom_ = zoom_;
    other.center_ = center_;
    other.update();
    update();
}

void ImagePreview::reset_view() {
    set_view(1.0, {0.5, 0.5});
}

bool ImagePreview::event(QEvent *event) {
    const auto type = event->type();
    if (linked_ && (type == QEvent::Resize || type == QEvent::Show || type == QEvent::Hide)) {
        linked_->update();
    }
    return QWidget::event(event);
}

QRectF ImagePreview::viewport_rect() const {
    auto area = size();
    if (linked_ && linked_->isVisible()) {
        area = area.boundedTo(linked_->size());
    }
    QRectF viewport{QPointF(), QSizeF(area)};
    viewport.moveCenter(QRectF(rect()).center());
    return viewport;
}

QSizeF ImagePreview::image_size(double zoom) const {
    if (image_.isNull()) {
        return {};
    }
    const auto viewport = viewport_rect();
    const double fit = qMin(1.0, qMin(viewport.width() / image_.width(), viewport.height() / image_.height()));
    return QSizeF(image_.size()) * (fit * zoom);
}

QPointF ImagePreview::bounded_center(const QPointF &center, const QSizeF &size) const {
    const auto viewport = viewport_rect();
    const auto bounded = [](double coordinate, double view_extent, double image_extent) {
        if (image_extent <= view_extent) {
            return 0.5;
        }
        const double margin = view_extent / (2.0 * image_extent);
        return qBound(margin, coordinate, 1.0 - margin);
    };
    return {bounded(center.x(), viewport.width(), size.width()), bounded(center.y(), viewport.height(), size.height())};
}

QRectF ImagePreview::image_rect() const {
    const auto size = image_size(zoom_);
    const auto center = bounded_center(center_, size);
    const QPointF origin = viewport_rect().center() - QPointF(center.x() * size.width(), center.y() * size.height());
    return {origin, size};
}

void ImagePreview::set_view(double zoom, const QPointF &center) {
    zoom_ = zoom;
    center_ = bounded_center(center, image_size(zoom));
    if (linked_) {
        linked_->zoom_ = zoom_;
        linked_->center_ = center_;
        linked_->update();
    }
    update();
}

void ImagePreview::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#eef3f9"));
    if (image_.isNull()) {
        painter.setPen(QColor("#536b85"));
        painter.drawText(rect(), Qt::AlignCenter, tr("请选择或粘贴图片"));
        return;
    }
    painter.setClipRect(viewport_rect());
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(image_rect(), image_);
}

void ImagePreview::wheelEvent(QWheelEvent *event) {
    const int pixels = event->pixelDelta().y();
    const double steps = pixels != 0 ? pixels / 40.0 : event->angleDelta().y() / 120.0;
    const auto current = image_rect();
    if (current.isEmpty() || steps == 0.0) {
        event->ignore();
        return;
    }
    event->accept();
    const double zoom = qBound(1.0, zoom_ * std::pow(1.2, steps), 16.0);
    if (zoom == zoom_) {
        return;
    }
    const auto cursor = event->position();
    const double x = qBound(0.0, (cursor.x() - current.left()) / current.width(), 1.0);
    const double y = qBound(0.0, (cursor.y() - current.top()) / current.height(), 1.0);
    const auto offset = cursor - viewport_rect().center();
    const auto size = image_size(zoom);
    set_view(zoom, {x - offset.x() / size.width(), y - offset.y() / size.height()});
}

void ImagePreview::mousePressEvent(QMouseEvent *event) {
    const auto area = image_rect();
    const auto viewport = viewport_rect();
    if (event->button() == Qt::LeftButton && area.contains(event->position()) && viewport.contains(event->position()) &&
        (area.width() > viewport.width() || area.height() > viewport.height())) {
        dragging_ = true;
        drag_position_ = event->position();
        setCursor(Qt::ClosedHandCursor);
    }
}

void ImagePreview::mouseMoveEvent(QMouseEvent *event) {
    if (!dragging_ || !event->buttons().testFlag(Qt::LeftButton)) {
        return;
    }
    const auto size = image_size(zoom_);
    if (!size.isEmpty()) {
        const auto delta = event->position() - drag_position_;
        const auto center = bounded_center(center_, size) - QPointF(delta.x() / size.width(), delta.y() / size.height());
        set_view(zoom_, center);
    }
    drag_position_ = event->position();
}

void ImagePreview::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && dragging_) {
        dragging_ = false;
        unsetCursor();
    }
}

bool save_desktop_image(QWidget &parent, const QImage &image, const QString &suggested_path) {
    QFileDialog dialog(&parent, QObject::tr("保存图片"), {}, QObject::tr("PNG 图像 (*.png)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("png");
    dialog.selectFile(suggested_path.isEmpty() ? QObject::tr("截图.png") : suggested_path);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QSaveFile file(dialog.selectedFiles().front());
    if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit()) {
        QMessageBox::warning(&parent, QObject::tr("保存图片"), QObject::tr("无法写入图片。"));
        return false;
    }
    return true;
}

void pin_desktop_image(const QImage &image, QPoint position) {
    if (!image.isNull()) {
        auto *window = new PinnedImage(image, position, DesktopSettings::load().pin_image_glow);
        window->show();
    }
}

void set_pinned_image_glow(bool enabled) {
    for (auto *window : QApplication::topLevelWidgets()) {
        if (auto *pin = dynamic_cast<PinnedImage *>(window)) {
            pin->set_glow(enabled);
        }
    }
}

void open_annotation_window(const QImage &image, QWidget *parent, std::function<void(QImage)> complete) {
    auto *window = new QWidget(parent, Qt::Window);
    window->setAttribute(Qt::WA_DeleteOnClose);
    if (parent) {
        window->setWindowModality(Qt::WindowModal);
    }
    window->setWindowTitle(complete ? QObject::tr("ak_ocr 图片标注") : QObject::tr("ak_ocr 截图标注"));
    auto *layout = new QVBoxLayout(window);
    auto *toolbar = new QHBoxLayout;
    auto *width = new QSlider(Qt::Horizontal, window);
    width->setObjectName("annotationWidth");
    width->setRange(minimum_line_width, maximum_line_width);
    width->setPageStep(5);
    width->setFixedWidth(110);
    width->setAccessibleName(QObject::tr("线宽"));
    auto *width_value = new QLabel(window);
    width_value->setMinimumWidth(width_value->fontMetrics().horizontalAdvance("64 px"));
    auto *canvas = new AnnotationCanvas(image, [width, width_value](int value, bool selected) {
        const QSignalBlocker blocked(width);
        width->setValue(value);
        width_value->setText(QObject::tr("%1 px").arg(value));
        width->setToolTip(selected ? QObject::tr("调整选中图形的线宽") : QObject::tr("调整绘制线宽，也可在画布上滚动"));
    });
    canvas->setObjectName("annotationCanvas");
    QObject::connect(width, &QSlider::valueChanged, canvas, &AnnotationCanvas::set_width);
    auto *tools = new QComboBox(window);
    tools->addItems({QObject::tr("画笔"), QObject::tr("矩形"), QObject::tr("箭头")});
    QObject::connect(tools, &QComboBox::currentIndexChanged, canvas, [canvas](int index) {
        canvas->set_tool(static_cast<Tool>(index));
    });
    toolbar->addWidget(tools);
    const auto button = [&](const QString &label, auto action) {
        auto *control = new QPushButton(label, window);
        QObject::connect(control, &QPushButton::clicked, window, action);
        toolbar->addWidget(control);
    };
    button(QObject::tr("颜色"), [canvas] {
        const auto color = QColorDialog::getColor(canvas->color(), canvas);
        if (color.isValid()) {
            canvas->set_color(color);
        }
    });
    auto *width_label = new QLabel(QObject::tr("线宽"), window);
    width_label->setBuddy(width);
    toolbar->addWidget(width_label);
    toolbar->addWidget(width);
    toolbar->addWidget(width_value);
    button(QObject::tr("撤销"), [canvas] { canvas->undo(); });
    toolbar->addStretch();
    button(QObject::tr("复制"), [canvas] { QApplication::clipboard()->setImage(canvas->rendered()); });
    if (complete) {
        button(QObject::tr("完成标注"), [window, canvas, complete = std::move(complete)] {
            complete(canvas->rendered());
            window->close();
        });
    } else {
        button(QObject::tr("保存"), [window, canvas] { save_desktop_image(*window, canvas->rendered()); });
    }
    new QShortcut(QKeySequence::Undo, window, [canvas] { canvas->undo(); });
    new QShortcut(QKeySequence(Qt::Key_Escape), window, [window] { window->close(); });
    layout->addLayout(toolbar);
    layout->addWidget(canvas, 1);
    window->resize(qBound(420, image.width() + 20, 980), qBound(280, image.height() + 58, 690));
    window->show();
}
