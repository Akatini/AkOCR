#include "image_windows.h"

#include "capture_panel.h"
#include "desktop_settings.h"
#include "desktop_theme.h"
#include "desktop_toolbar.h"

#include <QtMath>
#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFocusEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPathStroker>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QScopedValueRollback>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStringList>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace {

class LayeredFrameBuffer {
public:
    LayeredFrameBuffer() = default;
    LayeredFrameBuffer(const LayeredFrameBuffer &) = delete;
    LayeredFrameBuffer &operator=(const LayeredFrameBuffer &) = delete;

    ~LayeredFrameBuffer() {
        if (previous_) {
            SelectObject(dc_, previous_);
        }
        if (bitmap_) {
            DeleteObject(bitmap_);
        }
        if (dc_) {
            DeleteDC(dc_);
        }
    }

    QImage create(const QSize &pixels, qreal ratio) {
        if (!dc_) {
            return {};
        }
        if (pixels != size_ && !resize(pixels)) {
            return {};
        }
        QImage frame(static_cast<uchar *>(bits_), pixels.width(), pixels.height(), pixels.width() * 4,
                     QImage::Format_ARGB32_Premultiplied);
        frame.setDevicePixelRatio(ratio);
        return frame;
    }

    HDC dc() const noexcept { return dc_; }

private:
    bool resize(const QSize &pixels) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = pixels.width();
        info.bmiHeader.biHeight = -pixels.height();
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        const auto bitmap = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap) {
            return false;
        }
        const auto previous = SelectObject(dc_, bitmap);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(bitmap);
            return false;
        }
        if (bitmap_) {
            DeleteObject(bitmap_);
        } else {
            previous_ = previous;
        }
        bitmap_ = bitmap;
        bits_ = bits;
        size_ = pixels;
        return true;
    }

    HDC dc_ = CreateCompatibleDC(nullptr);
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
    void *bits_ = nullptr;
    QSize size_;
};

class AnnotationCanvas;

QRect native_screen_rect(const QScreen *screen) {
    return {screen->geometry().topLeft(), (QSizeF(screen->geometry().size()) * screen->devicePixelRatio()).toSize()};
}

QScreen *screen_at_native_point(const QPoint &point) {
    for (auto *screen : QGuiApplication::screens()) {
        if (native_screen_rect(screen).contains(point)) {
            return screen;
        }
    }
    return nullptr;
}

class PinnedImage final : public QWidget {
public:
    PinnedImage(const QImage &image, QPoint position, bool glow)
        : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint), image_(image), glow_enabled_(glow) {
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        setWindowTitle(tr("AkOCR 贴图"));
        setCursor(Qt::ArrowCursor);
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
        zoom_timer_.setTimerType(Qt::PreciseTimer);
        zoom_timer_.setInterval(16);
        connect(&zoom_timer_, &QTimer::timeout, this, &PinnedImage::advance_zoom);
        close_shortcut_ = new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
        new QShortcut(QKeySequence::Copy, this, [this] {
            if (!annotation_) {
                QApplication::clipboard()->setImage(image_);
            }
        });
    }

    void set_glow(bool enabled) {
        if (enabled == glow_enabled_) {
            return;
        }
        const auto image_frame = contentsRect().translated(pos());
        glow_enabled_ = enabled;
        const auto bounds = glow_bounds(image_frame);
        place_frame(image_frame, zoom_timer_.isActive() ? geometry().united(bounds) : bounds);
    }

private:
    static constexpr int glow_width = 6;
    void begin_annotation();
    void draw_annotation(QPainter &painter, const QRect &content) const;

    bool eventFilter(QObject *object, QEvent *event) override {
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        if (event->type() == QEvent::DevicePixelRatioChange) {
            QTimer::singleShot(0, this, &PinnedImage::refresh_frame);
        }
#endif
        return QWidget::eventFilter(object, event);
    }

    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        if (auto *window = windowHandle(); window && QGuiApplication::platformName() == "windows") {
            window->installEventFilter(this);
            connect(window, &QWindow::screenChanged, this, &PinnedImage::refresh_frame,
                    Qt::ConnectionType(Qt::QueuedConnection | Qt::UniqueConnection));
        }
        refresh_frame();
    }

    void refresh_frame() {
        if (isVisible()) {
            place_frame(contentsRect().translated(pos()), geometry());
        }
    }

    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override {
        if (syncing_frame_geometry_ && type == "windows_generic_MSG") {
            const auto *event = static_cast<MSG *>(message);
            if (event->message == WM_WINDOWPOSCHANGING) {
                auto *position = reinterpret_cast<WINDOWPOS *>(event->lParam);
                // The layered update has already applied the window position and size.
                position->flags |= SWP_NOMOVE | SWP_NOSIZE | SWP_NOREDRAW;
            }
        }
        return QWidget::nativeEvent(type, message, result);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(rect(), Qt::transparent);
        painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
        draw_frame(painter, contentsRect());
    }

    void draw_frame(QPainter &painter, const QRect &content) const {
        if (glow_enabled_) {
            painter.save();
            painter.setClipRegion(QRegion(glow_bounds(content)).subtracted(QRegion(content)));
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
        if (!annotation_) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(content, image_);
        }
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (annotation_) {
            return;
        }
        if (event->button() == Qt::LeftButton) {
            settle_current_zoom();
            drag_offset_ = event->globalPosition().toPoint() - pos();
            native_drag_ = false;
            if (QGuiApplication::platformName() == "windows") {
                POINT cursor{};
                RECT frame{};
                const auto window = reinterpret_cast<HWND>(winId());
                // 跨屏时 Qt 的全局坐标以各屏为原点换算，跨过边界会跳变；拖动改用物理像素。
                if (GetCursorPos(&cursor) && GetWindowRect(window, &frame)) {
                    drag_offset_ = QPoint(cursor.x - frame.left, cursor.y - frame.top);
                    drag_anchor_ = QPointF(qreal(cursor.x - frame.left) / qMax(1, frame.right - frame.left),
                                           qreal(cursor.y - frame.top) / qMax(1, frame.bottom - frame.top));
                    native_drag_ = true;
                }
            }
        } else if (event->button() == Qt::RightButton) {
            QMenu menu(this);
            auto *annotate = menu.addAction(tr("编辑"));
            auto *outline = menu.addAction(glow_enabled_ ? tr("关闭描边") : tr("开启描边"));
            menu.addAction(tr("复制"), this, [this] { QApplication::clipboard()->setImage(image_); });
            menu.addAction(tr("保存"), this, [this] { save_desktop_image(*this, image_); });
            menu.addAction(tr("关闭贴图"), this, &QWidget::close);
            auto *chosen = menu.exec(event->globalPosition().toPoint());
            if (chosen == annotate) {
                begin_annotation();
            } else if (chosen == outline) {
                set_glow(!glow_enabled_);
            }
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (annotation_ || !event->buttons().testFlag(Qt::LeftButton)) {
            return;
        }
        if (native_drag_) {
            POINT cursor{};
            if (GetCursorPos(&cursor)) {
                move_with_native_cursor(QPoint(cursor.x, cursor.y));
            }
            return;
        }
        const auto position = event->globalPosition().toPoint() - drag_offset_;
        if (position != pos()) {
            // Move the layered image with its current size and pixels.
            place_frame(contentsRect().translated(position), QRect(position, size()));
        }
    }

    void move_with_native_cursor(const QPoint &cursor) {
        RECT frame{};
        if (!GetWindowRect(reinterpret_cast<HWND>(winId()), &frame)) {
            return;
        }
        const QSize current_size(frame.right - frame.left, frame.bottom - frame.top);
        QSizeF native_size = current_size;
        const QPoint center(qRound(cursor.x() - drag_anchor_.x() * native_size.width() + native_size.width() / 2),
                            qRound(cursor.y() - drag_anchor_.y() * native_size.height() + native_size.height() / 2));
        auto *destination = screen_at_native_point(center);
        if (!destination) {
            destination = screen();
        }
        if (!destination) {
            return;
        }
        if (!qFuzzyCompare(destination->devicePixelRatio(), devicePixelRatioF())) {
            // 跨到缩放不同的屏幕后，窗口的物理尺寸会随 DPR 变化；抓取点按比例落在新尺寸上。
            native_size = QSizeF(size()) * destination->devicePixelRatio();
        }
        const QPoint native_top_left(qRound(cursor.x() - drag_anchor_.x() * native_size.width()),
                                     qRound(cursor.y() - drag_anchor_.y() * native_size.height()));
        // native_top_left 是窗口左上角的物理像素；按目标屏幕的缩放原点和比例还原成 Qt 坐标。
        const auto origin = destination->geometry().topLeft();
        const auto ratio = destination->devicePixelRatio();
        const QPoint position(qRound(origin.x() + (native_top_left.x() - origin.x()) / ratio),
                              qRound(origin.y() + (native_top_left.y() - origin.y()) / ratio));
        if (position == pos() && destination == screen()) {
            return;
        }
        const QRect bounds(position, size());
        const auto content = contentsRect();
        setUpdatesEnabled(false);
        // 让 Qt 自己完成跨屏移动，屏幕归属和 DPR 才会随之更新；随后再按目标屏幕提交分层像素。
        set_frame_geometry(content, bounds);
        if (isVisible() && QGuiApplication::platformName() == "windows") {
            if (present_layered_frame(content, bounds, destination)) {
                return;
            }
        }
        setUpdatesEnabled(true);
        update();
    }

    void mouseDoubleClickEvent(QMouseEvent *event) override {
        if (!annotation_ && event->button() == Qt::LeftButton) {
            event->accept();
            close();
        } else {
            QWidget::mouseDoubleClickEvent(event);
        }
    }

    void wheelEvent(QWheelEvent *event) override {
        const int pixels = event->pixelDelta().y();
        const double steps = pixels != 0 ? pixels / 40.0 : event->angleDelta().y() / 120.0;
        if (annotation_ || steps == 0.0 || event->buttons().testFlag(Qt::LeftButton)) {
            event->ignore();
            return;
        }

        event->accept();
        const double target = qBound(minimum_zoom_, target_zoom_ * std::pow(1.2, steps), maximum_zoom_);
        if (target == target_zoom_) {
            return;
        }
        if (!zoom_timer_.isActive() || last_wheel_position_ != event->globalPosition()) {
            const auto content = contentsRect();
            const auto cursor = event->position() - content.topLeft();
            anchor_fraction_ = {qBound(0.0, cursor.x() / content.width(), 1.0),
                                qBound(0.0, cursor.y() / content.height(), 1.0)};
            anchor_position_ = pos() + content.topLeft() + scaled_anchor(content.size());
            last_wheel_position_ = event->globalPosition();
        }
        target_zoom_ = target;
        if (!zoom_timer_.isActive()) {
            frame_clock_.start();
            zoom_timer_.start();
        }
    }

    QPointF scaled_anchor(const QSize &size) const {
        return {anchor_fraction_.x() * size.width(), anchor_fraction_.y() * size.height()};
    }

    QRect image_frame_for(double zoom) const {
        const auto size = (initial_image_size_ * zoom).toSize().expandedTo(QSize(1, 1));
        return {(anchor_position_ - scaled_anchor(size)).toPoint(), size};
    }

    QRect glow_bounds(const QRect &image_frame) const {
        const int margin = glow_enabled_ ? glow_width : 0;
        return image_frame.adjusted(-margin, -margin, margin, margin);
    }

    void settle_current_zoom() {
        if (zoom_timer_.isActive()) {
            zoom_timer_.stop();
            target_zoom_ = zoom_;
            const auto image_frame = contentsRect().translated(pos());
            place_frame(image_frame, glow_bounds(image_frame));
        }
    }

    void set_frame_geometry(const QRect &content, const QRect &bounds) {
        setContentsMargins(content.left(), content.top(), bounds.width() - content.right() - 1, bounds.height() - content.bottom() - 1);
        if (bounds != geometry()) {
            setGeometry(bounds);
        }
    }

    bool present_layered_frame(const QRect &content, const QRect &bounds, const QScreen *target_screen = nullptr) {
        const auto window = reinterpret_cast<HWND>(winId());
        if (!(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED)) {
            return false;
        }
        const auto ratio = devicePixelRatioF();
        const auto *presentation_screen = target_screen ? target_screen : QGuiApplication::screenAt(bounds.center());
        if (presentation_screen && !qFuzzyCompare(presentation_screen->devicePixelRatio(), ratio)) {
            return false;
        }
        const auto pixels = (QSizeF(bounds.size()) * ratio).toSize();
        auto frame = frame_buffer_.create(pixels, ratio);
        if (frame.isNull()) {
            return false;
        }
        frame.fill(Qt::transparent);
        {
            QPainter painter(&frame);
            draw_frame(painter, content);
            if (annotation_) {
                draw_annotation(painter, content);
            }
        }

        // 拖动时窗口可能刚换屏，screen() 还未更新，沿用调用方指定的目标屏幕。
        const auto *frame_screen = target_screen ? target_screen : screen();
        if (!frame_screen) {
            return false;
        }
        const auto screen_origin = frame_screen->geometry().topLeft();
        const auto native_position = screen_origin + (bounds.topLeft() - screen_origin) * ratio;
        const POINT destination{native_position.x(), native_position.y()};
        const SIZE size{pixels.width(), pixels.height()};
        const POINT source{0, 0};
        const BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        // Present the new pixels and the new bounds in the same layered-window update.
        UPDATELAYEREDWINDOWINFO update{};
        update.cbSize = sizeof(update);
        update.pptDst = bounds.topLeft() != geometry().topLeft() ? &destination : nullptr;
        update.psize = &size;
        update.hdcSrc = frame_buffer_.dc();
        update.pptSrc = &source;
        update.pblend = &blend;
        update.dwFlags = ULW_ALPHA;
        if (!UpdateLayeredWindowIndirect(window, &update)) {
            qWarning("Cannot present a layered pin frame (Win32 error %lu)", GetLastError());
            return false;
        }
        const QScopedValueRollback syncing(syncing_frame_geometry_, true);
        set_frame_geometry(content, bounds);
        return true;
    }

    void place_frame(const QRect &image_frame, const QRect &bounds, const QScreen *target_screen = nullptr) {
        const auto local = image_frame.translated(-bounds.topLeft());
        if (annotation_) {
            annotation_->move(local.topLeft());
        }
        const bool native = isVisible() && QGuiApplication::platformName() == "windows";
        if (native) {
            // Keep Qt's backing store from submitting an older frame after the layered update.
            setUpdatesEnabled(false);
            if (present_layered_frame(local, bounds, target_screen)) {
                return;
            }
        }
        set_frame_geometry(local, bounds);
        if (native) {
            setUpdatesEnabled(true);
        }
        update();
    }

    void advance_zoom() {
        const auto elapsed = frame_clock_.restart();
        constexpr double response_ms = 35.0;
        const auto remaining = target_zoom_ - zoom_;
        const auto longest_side = qMax(initial_image_size_.width(), initial_image_size_.height());
        const bool settled = qAbs(remaining) * longest_side < 0.5;
        if (settled) {
            zoom_ = target_zoom_;
            zoom_timer_.stop();
        } else {
            zoom_ += remaining * (1.0 - std::exp(-elapsed / response_ms));
        }
        const auto image_frame = image_frame_for(zoom_);
        auto bounds = geometry();
        if (settled) {
            bounds = glow_bounds(image_frame);
        } else if (!bounds.contains(glow_bounds(image_frame_for(target_zoom_)))) {
            // Leave room for another scroll step so the image can animate inside one native surface.
            const auto reserve = qMin(maximum_zoom_, target_zoom_ * 1.2);
            bounds = bounds.united(glow_bounds(image_frame_for(reserve)));
        }
        if (bounds != geometry() || image_frame != contentsRect().translated(pos())) {
            place_frame(image_frame, bounds);
        }
    }

    QImage image_;
    bool glow_enabled_;
    bool syncing_frame_geometry_ = false;
    LayeredFrameBuffer frame_buffer_;
    QSizeF initial_image_size_;
    double minimum_zoom_ = 1.0;
    double maximum_zoom_ = 1.0;
    double zoom_ = 1.0;
    double target_zoom_ = 1.0;
    QPointF anchor_fraction_;
    QPointF anchor_position_;
    QPointF last_wheel_position_;
    QElapsedTimer frame_clock_;
    QTimer zoom_timer_;
    QPoint drag_offset_;
    QPointF drag_anchor_;
    bool native_drag_ = false;
    QWidget *annotation_ = nullptr;
    AnnotationCanvas *annotation_canvas_ = nullptr;
    QShortcut *close_shortcut_;
};

enum class Tool { pen, rectangle, arrow, eraser, text };

constexpr int minimum_line_width = 1;
constexpr int maximum_line_width = 64;
constexpr int default_line_width = 3;
constexpr int default_eraser_width = 18;

bool is_freehand(Tool tool) {
    return tool == Tool::pen || tool == Tool::eraser;
}

bool is_shape(Tool tool) {
    return tool == Tool::rectangle || tool == Tool::arrow;
}

struct Stroke {
    Tool tool;
    QColor color;
    int width;
    QVector<QPointF> points;
    QString text;
    QFont font;
};

QVector<QPointF> control_points(const Stroke &stroke) {
    if (stroke.tool == Tool::arrow) {
        return {stroke.points.front(), stroke.points.back()};
    }
    const auto rect = QRectF(stroke.points.front(), stroke.points.back()).normalized();
    return {rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
}

struct AnnotationControls {
    int width;
    bool selected;
    bool can_undo;
    bool can_redo;
    bool erasing;
};

QPainterPath shape_path(const Stroke &stroke) {
    const auto first = stroke.points.front();
    const auto last = stroke.points.back();
    QPainterPath path;
    if (stroke.tool == Tool::eraser) {
        path.moveTo(first);
        for (qsizetype index = 1; index < stroke.points.size(); ++index) {
            path.lineTo(stroke.points[index]);
        }
    } else if (stroke.tool == Tool::rectangle) {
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

QRectF text_bounds(const Stroke &stroke, const QSize &image_size, const QFontMetricsF &metrics) {
    const auto lines = stroke.text.split(QLatin1Char('\n'));
    qreal width = 0.0;
    for (const auto &line : lines) {
        width = qMax(width, metrics.horizontalAdvance(line));
    }
    const QSizeF size(width, metrics.height() + (lines.size() - 1) * metrics.lineSpacing());
    const auto anchor = stroke.points.front();
    const QPointF top_left(qMin(anchor.x(), qMax(0.0, image_size.width() - size.width())),
                           qMin(anchor.y(), qMax(0.0, image_size.height() - size.height())));
    return {top_left, size};
}

void draw_stroke(QPainter &painter, const Stroke &stroke, const QSize &image_size) {
    if (stroke.tool == Tool::text) {
        painter.setFont(stroke.font);
        painter.setPen(stroke.color);
        const QFontMetricsF metrics(stroke.font, painter.device());
        const auto bounds = text_bounds(stroke, image_size, metrics);
        auto baseline = bounds.topLeft() + QPointF(0, metrics.ascent());
        for (const auto &line : stroke.text.split(QLatin1Char('\n'))) {
            painter.drawText(baseline, line);
            baseline.ry() += metrics.lineSpacing();
        }
        return;
    }
    const bool erasing = stroke.tool == Tool::eraser;
    if (erasing) {
        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    }
    painter.setPen(QPen(erasing ? QColor(Qt::black) : stroke.color, stroke.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (!is_freehand(stroke.tool)) {
        painter.drawPath(shape_path(stroke));
    } else if (stroke.points.size() == 1) {
        painter.drawPoint(stroke.points.front());
    } else {
        painter.drawPolyline(stroke.points.constData(), stroke.points.size());
    }
    if (erasing) {
        painter.restore();
    }
}

class TextInputFrame final : public QWidget {
public:
    static constexpr int inset = 5;

    TextInputFrame(QWidget &parent, bool layered)
        : QWidget(&parent), input_(new QPlainTextEdit(this)) {
        if (layered) {
            // The frame has its own surface above the pin's manually drawn image.
            setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
            setAttribute(Qt::WA_TranslucentBackground);
            setUpdatesEnabled(true);
        }
        connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, [this] { update(); });
        setObjectName("imageTextFrame");
        setMouseTracking(true);
        input_->setObjectName("imageTextInput");
        input_->setAccessibleName(tr("图片文字"));
        input_->setFrameShape(QFrame::NoFrame);
        input_->setLineWrapMode(QPlainTextEdit::NoWrap);
        input_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        input_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        input_->setTabChangesFocus(true);
        input_->document()->setDocumentMargin(0);
        auto *layout = new QVBoxLayout(this);
        layout->setSizeConstraint(QLayout::SetNoConstraint);
        layout->setContentsMargins(inset, inset, inset, inset);
        layout->addWidget(input_);
        hide();
    }

    QPlainTextEdit &input() const { return *input_; }

    void set_text_color(const QColor &color) {
        input_->setStyleSheet(QStringLiteral("QPlainTextEdit { background: transparent; border: none; color: %1; }")
                                  .arg(color.name()));
    }

    Qt::Edges corner_at(const QPoint &position) const {
        const auto x = position.x() < width() / 2 ? Qt::LeftEdge : Qt::RightEdge;
        const auto y = position.y() < height() / 2 ? Qt::TopEdge : Qt::BottomEdge;
        const auto corner = QPoint(x == Qt::LeftEdge ? 0 : width() - 1, y == Qt::TopEdge ? 0 : height() - 1);
        return qAbs(position.x() - corner.x()) <= inset && qAbs(position.y() - corner.y()) <= inset
            ? x | y : Qt::Edges{};
    }

private:
    void paintEvent(QPaintEvent *) override {
        const auto colors = DesktopTheme::instance().colors(*this);
        QPainter painter(this);
        const auto outline = rect().adjusted(2, 2, -3, -3);
        painter.setPen(QPen(colors.accent, 2));
        painter.drawRect(outline);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors.accent);
        for (const auto &corner : {outline.topLeft(), outline.topRight(), outline.bottomLeft(), outline.bottomRight()}) {
            painter.drawRect(QRect(corner - QPoint(2, 2), QSize(inset, inset)));
        }
    }

    QPlainTextEdit *input_;
};

class AnnotationCanvas final : public QWidget {
public:
    AnnotationCanvas(const QImage &image, QWidget &parent, bool fill_canvas, bool layered, QSpinBox &text_size,
                     std::function<void(AnnotationControls)> show_controls, std::function<void()> redraw)
        : QWidget(&parent), image_(image), text_frame_(new TextInputFrame(*this, layered)),
          text_input_(&text_frame_->input()), text_size_(text_size),
          show_controls_(std::move(show_controls)), redraw_(std::move(redraw)), fill_canvas_(fill_canvas) {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, [this] { update(); });
        text_frame_->installEventFilter(this);
        text_input_->installEventFilter(this);
        text_input_->viewport()->installEventFilter(this);
        text_frame_->set_text_color(color_);
        connect(text_input_, &QPlainTextEdit::textChanged, this, [this] {
            position_text_input();
            refresh_controls();
        });
        refresh_controls();
    }

    void set_tool(Tool tool) {
        commit_text();
        tool_ = tool;
        if (!shape_drag_) {
            select(std::nullopt);
        }
        wheel_steps_ = 0.0;
        refresh_controls();
        refresh_pointer();
    }
    void choose_color() {
        const QScopedValueRollback choosing(choosing_color_, true);
        const auto color = QColorDialog::getColor(color_, text_anchor_ ? &text_frame() : this);
        if (color.isValid()) {
            color_ = color;
            text_frame_->set_text_color(color_);
            refresh_pointer();
        }
        if (text_anchor_) {
            focus_text_input();
        }
    }
    QColor color() const { return color_; }
    QWidget &text_frame() const { return *text_frame_; }

    void set_text_font(const QString &family, int size) {
        text_font_.setFamily(family);
        text_font_.setPixelSize(size);
        position_text_input();
    }

    void commit_text() {
        if (!text_anchor_) {
            return;
        }
        if (text_input_->hasFocus()) {
            QGuiApplication::inputMethod()->commit();
        }
        if (has_text()) {
            strokes_.push_back(text_stroke());
            record_edit(strokes_.size() - 1);
        }
        discard_text();
        update_canvas();
    }

    void discard_text() {
        if (!text_anchor_) {
            return;
        }
        text_anchor_.reset();
        text_drag_.reset();
        const QSignalBlocker blocked(text_input_);
        text_frame_->hide();
        text_input_->clear();
        refresh_controls();
    }

    void set_width(int width) {
        if (shape_drag_) {
            refresh_controls();
            return;
        }
        auto &brush_width = tool_ == Tool::eraser ? eraser_width_ : width_;
        if (drawing_) {
            strokes_.back().width = width;
            brush_width = width;
        } else if (selected_) {
            auto &stroke = strokes_[*selected_];
            if (width != stroke.width) {
                auto before = stroke;
                stroke.width = width;
                record_edit(*selected_, std::move(before));
            }
        } else {
            brush_width = width;
        }
        refresh_controls();
        refresh_pointer();
        update_canvas();
    }
    void undo() {
        if (press_position_) {
            return;
        }
        commit_text();
        if (applied_edits_ == 0) {
            return;
        }
        const auto &action = history_[--applied_edits_];
        if (action.before) {
            strokes_[action.index] = *action.before;
            selected_ = tool_ != Tool::eraser && tool_ != Tool::text && is_shape(action.before->tool)
                ? std::optional<std::size_t>{action.index} : std::nullopt;
        } else {
            strokes_.pop_back();
            if (selected_ == action.index) {
                selected_.reset();
            }
        }
        wheel_steps_ = 0.0;
        refresh_controls();
        refresh_pointer();
        update_canvas();
    }
    void redo() {
        if (applied_edits_ == history_.size() || press_position_ || has_text()) {
            return;
        }
        const auto &action = history_[applied_edits_++];
        if (action.before) {
            strokes_[action.index] = action.after;
        } else {
            strokes_.push_back(action.after);
        }
        selected_ = tool_ != Tool::eraser && tool_ != Tool::text && is_shape(action.after.tool)
            ? std::optional<std::size_t>{action.index} : std::nullopt;
        wheel_steps_ = 0.0;
        refresh_controls();
        refresh_pointer();
        update_canvas();
    }
    QImage rendered() const {
        auto output = image_.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        output.setDevicePixelRatio(1);
        QPainter painter(&output);
        draw_annotations(painter, output.rect(), false);
        painter.end();
        output.setDevicePixelRatio(image_.devicePixelRatio());
        return output;
    }

private:
    struct HistoryAction {
        std::size_t index;
        std::optional<Stroke> before;
        Stroke after;
    };

    enum class DragTarget { control_point, arrow_body, top_edge, right_edge, bottom_edge, left_edge };

    struct ShapeDrag {
        Stroke before;
        DragTarget target;
        int control = -1;
    };

    struct TextDrag {
        QPointF cursor;
        QPointF anchor;
        QSize size;
        int font_size;
        Qt::Edges corner;
    };

    struct BrushCursor {
        double diameter = 0.0;
        double ratio = 0.0;
        QColor fill;
        QCursor icon;
    };

    void record_edit(std::size_t index, std::optional<Stroke> before = std::nullopt) {
        history_.erase(history_.begin() + applied_edits_, history_.end());
        history_.push_back({index, std::move(before), strokes_[index]});
        applied_edits_ = history_.size();
    }

    int current_width() const {
        if (drawing_) {
            return strokes_.back().width;
        }
        if (selected_) {
            return strokes_[*selected_].width;
        }
        return tool_ == Tool::eraser ? eraser_width_ : width_;
    }

    bool has_text() const {
        return text_anchor_ && !text_input_->toPlainText().trimmed().isEmpty();
    }

    Stroke text_stroke() const {
        return {Tool::text, color_, 0, {*text_anchor_}, text_input_->toPlainText(), text_font_};
    }

    void start_text(QPointF position) {
        commit_text();
        select(std::nullopt);
        text_anchor_ = to_image(position);
        position_text_input();
        text_frame_->show();
        text_frame_->raise();
        focus_text_input();
    }

    void focus_text_input() {
        text_frame_->window()->activateWindow();
        text_input_->setFocus(Qt::MouseFocusReason);
    }

    Qt::CursorShape text_drag_cursor(const QPoint &position) const {
        const auto corner = text_frame_->corner_at(position);
        if (!corner) {
            return Qt::SizeAllCursor;
        }
        return corner.testFlag(Qt::LeftEdge) == corner.testFlag(Qt::TopEdge) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
    }

    void begin_text_drag(const QPointF &global) {
        const auto stroke = text_stroke();
        const auto anchor = text_bounds(stroke, image_.size(), QFontMetricsF(stroke.font)).topLeft();
        const auto position = text_frame_->mapFromGlobal(global.toPoint());
        text_drag_ = TextDrag{global, anchor, text_frame_->size(), text_size_.value(), text_frame_->corner_at(position)};
        text_frame_->setCursor(text_drag_cursor(position));
    }

    void move_text_drag(const QPointF &global) {
        const auto &drag = *text_drag_;
        auto offset = global - drag.cursor;
        if (drag.corner) {
            const bool left = drag.corner.testFlag(Qt::LeftEdge);
            const bool top = drag.corner.testFlag(Qt::TopEdge);
            const QPointF diagonal(left ? -drag.size.width() : drag.size.width(),
                                   top ? -drag.size.height() : drag.size.height());
            const auto scale = 1 + QPointF::dotProduct(offset, diagonal) / QPointF::dotProduct(diagonal, diagonal);
            text_size_.setValue(qBound(text_size_.minimum(), qRound(drag.font_size * scale), text_size_.maximum()));
            offset = QPointF(left ? drag.size.width() - text_frame_->width() : 0,
                             top ? drag.size.height() - text_frame_->height() : 0);
        }
        const auto area = content();
        *text_anchor_ = bounded_point(drag.anchor + QPointF(offset.x() * image_.width() / area.width(),
                                                           offset.y() * image_.height() / area.height()));
        position_text_input();
    }

    void finish_text_drag(const QPointF &global) {
        if (global != text_drag_->cursor) {
            move_text_drag(global);
        }
        text_drag_.reset();
        focus_text_input();
    }

    bool handle_text_frame_mouse(QEvent *event) {
        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            const auto &mouse = *static_cast<QMouseEvent *>(event);
            if (mouse.button() == Qt::LeftButton) {
                begin_text_drag(mouse.globalPosition());
                return true;
            }
            break;
        }
        case QEvent::MouseMove: {
            const auto &mouse = *static_cast<QMouseEvent *>(event);
            if (text_drag_) {
                move_text_drag(mouse.globalPosition());
            } else {
                text_frame_->setCursor(text_drag_cursor(mouse.position().toPoint()));
            }
            return true;
        }
        case QEvent::MouseButtonRelease: {
            const auto &mouse = *static_cast<QMouseEvent *>(event);
            if (text_drag_ && mouse.button() == Qt::LeftButton) {
                finish_text_drag(mouse.globalPosition());
                return true;
            }
            break;
        }
        default:
            break;
        }
        return false;
    }

    void position_text_input() {
        if (!text_anchor_) {
            return;
        }
        const auto area = content().toAlignedRect().intersected(rect());
        if (area.isEmpty()) {
            return;
        }
        const auto stroke = text_stroke();
        const auto bounds = text_bounds(stroke, image_.size(), QFontMetricsF(stroke.font));
        auto font = stroke.font;
        font.setPixelSize(qMax(1, qRound(stroke.font.pixelSize() / image_pixels_per_view_pixel())));
        if (text_input_->font() != font) {
            text_input_->setFont(font);
        }
        const auto anchor = to_canvas(bounds.topLeft()).toPoint();
        const auto extent = to_canvas(bounds.bottomRight()).toPoint() - anchor;
        constexpr int padding = TextInputFrame::inset;
        const auto metrics = text_input_->fontMetrics();
        const int height = qMin(area.height(), qMax(extent.y(), metrics.height()) + 2 * padding + 1);
        const int min_width = qMin(2 * padding + 8, area.width());
        const int left = qBound(area.left(), anchor.x() - padding, area.right() + 1 - min_width);
        const int top = qBound(area.top(), anchor.y() - padding, area.bottom() + 1 - height);
        const int width = qMin(area.right() + 1 - left, qMax(metrics.horizontalAdvance("MMMM"), extent.x()) + 2 * padding + 2);
        const QPoint position(left, top);
        text_frame_->setGeometry(QRect(text_frame_->isWindow() ? mapToGlobal(position) : position, QSize(width, height)));
    }

    void refresh_controls() const {
        const bool draft = has_text();
        show_controls_({current_width(), selected_.has_value(),
                        !press_position_ && (applied_edits_ > 0 || draft),
                        !press_position_ && !draft && applied_edits_ < history_.size(), tool_ == Tool::eraser});
    }

    void update_canvas() {
        if (redraw_) {
            redraw_();
        } else {
            update();
        }
    }

    void select(std::optional<std::size_t> index) {
        if (selected_ != index) {
            selected_ = index;
            wheel_steps_ = 0.0;
            refresh_controls();
            update_canvas();
        }
    }

    QRectF content() const {
        if (fill_canvas_) {
            return rect();
        }
        const auto size = image_.size().scaled(rect().size(), Qt::KeepAspectRatio);
        return QRectF(QPointF((width() - size.width()) / 2.0, (height() - size.height()) / 2.0), size);
    }
    QPointF to_image(QPointF point) const {
        const auto area = content();
        return bounded_point({(point.x() - area.x()) * image_.width() / area.width(),
                              (point.y() - area.y()) * image_.height() / area.height()});
    }

    QPointF bounded_point(QPointF point) const {
        return {qBound(0.0, point.x(), image_.width() - 1.0), qBound(0.0, point.y(), image_.height() - 1.0)};
    }

    QPointF to_canvas(QPointF point) const {
        const auto area = content();
        return area.topLeft() + QPointF(point.x() * area.width() / image_.width(), point.y() * area.height() / image_.height());
    }
    double image_pixels_per_view_pixel() const {
        return image_.width() / qMax(1.0, content().width());
    }

    int handle_at(QPointF position) const {
        if (!selected_) {
            return -1;
        }
        const auto points = control_points(strokes_[*selected_]);
        int closest = -1;
        double distance = 49.0;
        for (int index = 0; index < points.size(); ++index) {
            const auto delta = position - to_canvas(points[index]);
            const auto squared = QPointF::dotProduct(delta, delta);
            if (squared < distance) {
                distance = squared;
                closest = index;
            }
        }
        return closest;
    }

    DragTarget body_drag_target(const Stroke &stroke, const QPointF &position) const {
        if (stroke.tool == Tool::arrow) {
            return DragTarget::arrow_body;
        }
        const QRectF box(to_canvas(stroke.points.front()), to_canvas(stroke.points.back()));
        const auto closest = std::min({std::pair{qAbs(position.y() - box.top()), DragTarget::top_edge},
                                       std::pair{qAbs(position.x() - box.right()), DragTarget::right_edge},
                                       std::pair{qAbs(position.y() - box.bottom()), DragTarget::bottom_edge},
                                       std::pair{qAbs(position.x() - box.left()), DragTarget::left_edge}});
        return closest.second;
    }

    static Qt::CursorShape drag_cursor(DragTarget target, bool dragging) {
        switch (target) {
        case DragTarget::top_edge:
        case DragTarget::bottom_edge:
            return Qt::SizeVerCursor;
        case DragTarget::left_edge:
        case DragTarget::right_edge:
            return Qt::SizeHorCursor;
        case DragTarget::arrow_body:
            return dragging ? Qt::ClosedHandCursor : Qt::OpenHandCursor;
        case DragTarget::control_point:
            return dragging ? Qt::ClosedHandCursor : Qt::SizeAllCursor;
        }
        return Qt::CrossCursor;
    }

    void set_drawing_cursor() {
        if (tool_ == Tool::text) {
            setCursor(Qt::IBeamCursor);
            return;
        }
        if (!is_freehand(tool_)) {
            setCursor(Qt::CrossCursor);
            return;
        }
        const bool erasing = tool_ == Tool::eraser;
        const int brush_width = erasing ? eraser_width_ : width_;
        const auto ratio = devicePixelRatioF();
        const auto viewport = content();
        const auto limit = qMax(2.0, qMax(viewport.width(), viewport.height()));
        const auto diameter = qBound(2.0, brush_width / image_pixels_per_view_pixel(), limit);
        const auto fill = erasing ? QColor() : color_;
        if (brush_cursor_.diameter != diameter || brush_cursor_.ratio != ratio || brush_cursor_.fill != fill) {
            const int center = qCeil((diameter / 2.0 + 2.0) * ratio);
            QPixmap pixmap(QSize(center * 2 + 1, center * 2 + 1));
            pixmap.setDevicePixelRatio(ratio);
            pixmap.fill(Qt::transparent);
            const auto origin = center / ratio;
            const QRectF circle(origin - diameter / 2.0, origin - diameter / 2.0, diameter, diameter);
            {
                QPainter painter(&pixmap);
                painter.setRenderHint(QPainter::Antialiasing);
                painter.setPen(QPen(QColor("#222222"), 2.0));
                painter.setBrush(erasing ? QBrush(Qt::NoBrush) : QBrush(fill));
                painter.drawEllipse(circle);
                painter.setPen(QPen(Qt::white, 0.8));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(circle);
            }
            brush_cursor_ = {diameter, ratio, fill, QCursor(pixmap)};
        }
        if (cursor() != brush_cursor_.icon) {
            setCursor(brush_cursor_.icon);
        }
    }

    void update_hover_cursor(const QPointF &position) {
        if (handle_at(position) >= 0) {
            setCursor(drag_cursor(DragTarget::control_point, false));
            return;
        }
        if (!content().contains(position)) {
            setCursor(Qt::ArrowCursor);
            return;
        }
        if (tool_ != Tool::eraser && tool_ != Tool::text) {
            if (const auto hit = annotation_at(position)) {
                setCursor(drag_cursor(body_drag_target(strokes_[*hit], position), false));
                return;
            }
        }
        set_drawing_cursor();
    }

    void refresh_pointer() {
        if (shape_drag_) {
            return;
        }
        if (pointer_position_ && !press_position_) {
            update_hover_cursor(*pointer_position_);
        } else {
            set_drawing_cursor();
        }
    }

    void move_control_point(Stroke &stroke, const ShapeDrag &drag, const QPointF &delta) const {
        const auto points = control_points(drag.before);
        const auto point = bounded_point(points[drag.control] + delta);
        if (stroke.tool == Tool::arrow) {
            if ((point - points[1 - drag.control]).manhattanLength() >= 1.0) {
                stroke.points[drag.control] = point;
            }
        } else {
            const auto box = QRectF(points[(drag.control + 2) % 4], point).normalized();
            if (box.width() >= 1.0 && box.height() >= 1.0) {
                stroke.points = {box.topLeft(), box.bottomRight()};
            }
        }
    }

    QRectF resize_rectangle_edge(QRectF box, DragTarget target, const QPointF &delta) const {
        const auto min_width = qMin(1.0, box.width());
        const auto min_height = qMin(1.0, box.height());
        switch (target) {
        case DragTarget::top_edge:
            box.setTop(qBound(0.0, box.top() + delta.y(), box.bottom() - min_height));
            break;
        case DragTarget::right_edge:
            box.setRight(qBound(box.left() + min_width, box.right() + delta.x(), image_.width() - 1.0));
            break;
        case DragTarget::bottom_edge:
            box.setBottom(qBound(box.top() + min_height, box.bottom() + delta.y(), image_.height() - 1.0));
            break;
        case DragTarget::left_edge:
            box.setLeft(qBound(0.0, box.left() + delta.x(), box.right() - min_width));
            break;
        default:
            break;
        }
        return box;
    }

    void move_shape(const QPointF &position) {
        auto &stroke = strokes_[*selected_];
        const auto &drag = *shape_drag_;
        const auto shift = position - *press_position_;
        const auto area = content();
        const QPointF delta(shift.x() * image_.width() / area.width(), shift.y() * image_.height() / area.height());
        if (delta.isNull()) {
            stroke.points = drag.before.points;
        } else if (drag.target == DragTarget::control_point) {
            move_control_point(stroke, drag, delta);
        } else if (drag.target == DragTarget::arrow_body) {
            const auto bounds = shape_path(drag.before).boundingRect();
            const QPointF offset(
                qBound(qMin(0.0, -bounds.left()), delta.x(), qMax(0.0, image_.width() - 1.0 - bounds.right())),
                qBound(qMin(0.0, -bounds.top()), delta.y(), qMax(0.0, image_.height() - 1.0 - bounds.bottom())));
            stroke.points = {drag.before.points.front() + offset, drag.before.points.back() + offset};
        } else {
            const QRectF box(drag.before.points.front(), drag.before.points.back());
            const auto resized = resize_rectangle_edge(box, drag.target, delta);
            stroke.points = {resized.topLeft(), resized.bottomRight()};
        }
        update_canvas();
    }

    std::optional<std::size_t> annotation_at(QPointF position) const {
        if (!content().contains(position)) {
            return std::nullopt;
        }
        const auto point = to_image(position);
        const auto margin = 10.0 * image_pixels_per_view_pixel();
        for (std::size_t count = strokes_.size(); count > 0; --count) {
            const auto index = count - 1;
            const auto &stroke = strokes_[index];
            if (stroke.tool == Tool::text) {
                if (tool_ == Tool::text && text_bounds(stroke, image_.size(), QFontMetricsF(stroke.font)).contains(point)) {
                    return index;
                }
                continue;
            }
            const bool erasing = stroke.tool == Tool::eraser;
            if (stroke.tool == Tool::pen || (tool_ == Tool::text && !erasing)) {
                continue;
            }
            const auto radius = (stroke.width + (erasing ? 0.0 : margin)) / 2.0;
            if (erasing && stroke.points.size() == 1) {
                const auto offset = point - stroke.points.front();
                if (QPointF::dotProduct(offset, offset) <= radius * radius) {
                    return std::nullopt;
                }
                continue;
            }
            const auto path = shape_path(stroke);
            if (!path.controlPointRect().adjusted(-radius, -radius, radius, radius).contains(point)) {
                continue;
            }
            QPainterPathStroker hit;
            hit.setWidth(radius * 2.0);
            hit.setCapStyle(Qt::RoundCap);
            hit.setJoinStyle(Qt::RoundJoin);
            if (hit.createStroke(path).contains(point)) {
                return erasing ? std::nullopt : std::optional<std::size_t>{index};
            }
        }
        return std::nullopt;
    }

    void paint_strokes(QPainter &painter, const QRectF &area, bool show_selection) const {
        painter.save();
        painter.setClipRect(area, Qt::IntersectClip);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        painter.translate(area.topLeft());
        painter.scale(area.width() / image_.width(), area.height() / image_.height());
        for (std::size_t index = 0; index < strokes_.size(); ++index) {
            const auto &stroke = strokes_[index];
            if (show_selection && selected_ == index) {
                painter.setPen(QPen(QColor(96, 173, 255, 180), stroke.width + 5.0 * image_pixels_per_view_pixel(),
                                    Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(shape_path(stroke));
            }
            draw_stroke(painter, stroke, image_.size());
        }
        painter.restore();
    }

    void draw_annotations(QPainter &painter, const QRectF &area, bool show_selection) const {
        const bool has_eraser = std::any_of(strokes_.begin(), strokes_.end(), [](const Stroke &stroke) {
            return stroke.tool == Tool::eraser;
        });
        if (!has_eraser) {
            paint_strokes(painter, area, show_selection);
            return;
        }

        // Erase only the annotation layer, then composite it onto the original image.
        const auto ratio = painter.device()->devicePixelRatioF();
        QImage layer((area.size() * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
        layer.setDevicePixelRatio(ratio);
        layer.fill(Qt::transparent);
        QPainter layer_painter(&layer);
        paint_strokes(layer_painter, QRectF(QPointF(), area.size()), show_selection);
        layer_painter.end();
        painter.drawImage(area.topLeft(), layer);
    }

public:
    void draw(QPainter &painter) const {
        const auto colors = DesktopTheme::instance().colors(*this);
        painter.fillRect(rect(), colors.canvas);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto area = content();
        painter.drawImage(area, image_);
        draw_annotations(painter, area, true);
        if (selected_) {
            const auto &stroke = strokes_[*selected_];
            const auto points = control_points(stroke);
            painter.setPen(QPen(colors.accent, 1.5));
            for (int index = 0; index < points.size(); ++index) {
                painter.setBrush(stroke.tool == Tool::arrow && index == 1 ? colors.accent_surface : colors.handle_fill);
                const auto position = to_canvas(points[index]);
                painter.drawRoundedRect(QRectF(position - QPointF(4, 4), QSizeF(8, 8)), 2, 2);
            }
        }
    }

private:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (!text_anchor_) {
            return QWidget::eventFilter(watched, event);
        }
        if (event->type() == QEvent::Wheel) {
            adjust_size_from_wheel(static_cast<QWheelEvent *>(event));
            return true;
        }
        if (watched == text_frame_ && handle_text_frame_mouse(event)) {
            return true;
        }
        if (watched == text_input_ && event->type() == QEvent::FocusOut && !choosing_color_ &&
            static_cast<QFocusEvent *>(event)->reason() != Qt::PopupFocusReason) {
            QTimer::singleShot(0, this, [this] {
                if (!choosing_color_ && !text_drag_ && !text_input_->hasFocus()) {
                    commit_text();
                }
            });
        }
        return QWidget::eventFilter(watched, event);
    }

    void resizeEvent(QResizeEvent *) override {
        position_text_input();
        refresh_pointer();
    }

    void enterEvent(QEnterEvent *event) override {
        pointer_position_ = event->position();
        refresh_pointer();
    }

    void leaveEvent(QEvent *) override {
        pointer_position_.reset();
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        draw(painter);
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        const auto position = event->position();
        pointer_position_ = position;
        if (tool_ == Tool::text) {
            if (text_anchor_) {
                const auto local = text_frame_->mapFromGlobal(event->globalPosition()).toPoint();
                if (!text_frame_->rect().contains(local)) {
                    commit_text();
                } else if (text_input_->geometry().contains(local)) {
                    // Transparent pixels of the native text frame can pass clicks to the pin.
                    focus_text_input();
                    text_input_->setTextCursor(text_input_->cursorForPosition(
                        text_input_->viewport()->mapFromGlobal(event->globalPosition()).toPoint()));
                } else {
                    begin_text_drag(event->globalPosition());
                }
            } else if (content().contains(position)) {
                start_text(position);
            }
            return;
        }
        const int handle = handle_at(position);
        if (handle < 0 && !content().contains(position)) {
            return;
        }
        press_position_ = position;
        if (tool_ == Tool::eraser) {
            begin_stroke();
            update_canvas();
            return;
        }
        if (const auto hit = handle >= 0 ? selected_ : annotation_at(position)) {
            select(hit);
            const auto &stroke = strokes_[*hit];
            const int control = handle_at(position);
            const auto target = control >= 0 ? DragTarget::control_point : body_drag_target(stroke, position);
            shape_drag_ = ShapeDrag{stroke, target, control};
            setCursor(drag_cursor(target, true));
        }
        refresh_controls();
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        pointer_position_ = event->position();
        if (text_drag_) {
            move_text_drag(event->globalPosition());
            return;
        }
        if (!press_position_) {
            update_hover_cursor(event->position());
            return;
        }
        if (shape_drag_) {
            move_shape(event->position());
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
            if (is_freehand(stroke.tool) || stroke.points.size() == 1) {
                stroke.points.push_back(point);
            } else {
                stroke.points.back() = point;
            }
        }
        update_canvas();
    }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (text_drag_ && event->button() == Qt::LeftButton) {
            finish_text_drag(event->globalPosition());
            return;
        }
        if (event->button() != Qt::LeftButton || !press_position_) {
            return;
        }
        pointer_position_ = event->position();
        if (shape_drag_) {
            move_shape(event->position());
            if (strokes_[*selected_].points != shape_drag_->before.points) {
                record_edit(*selected_, std::move(shape_drag_->before));
            }
            shape_drag_.reset();
            press_position_.reset();
            update_hover_cursor(event->position());
            refresh_controls();
            return;
        }
        if (drawing_ || event->position() != *press_position_ || (!selected_ && tool_ == Tool::pen)) {
            mouseMoveEvent(event);
        }
        press_position_.reset();
        if (!std::exchange(drawing_, false)) {
            select(annotation_at(event->position()));
            refresh_controls();
            refresh_pointer();
            return;
        }
        auto &stroke = strokes_.back();
        QRectF rectangle;
        if (stroke.tool == Tool::rectangle) {
            rectangle = QRectF(stroke.points.front(), stroke.points.back()).normalized();
        }
        if ((stroke.tool == Tool::rectangle && rectangle.isEmpty()) ||
            (stroke.tool == Tool::arrow && stroke.points.front() == stroke.points.back())) {
            strokes_.pop_back();
        } else {
            if (stroke.tool == Tool::rectangle) {
                stroke.points = {rectangle.topLeft(), rectangle.bottomRight()};
            }
            const auto index = strokes_.size() - 1;
            record_edit(index);
            if (!is_freehand(stroke.tool)) {
                select(index);
            }
        }
        refresh_controls();
        refresh_pointer();
        update_canvas();
    }

    void wheelEvent(QWheelEvent *event) override {
        pointer_position_ = event->position();
        adjust_size_from_wheel(event);
    }

    void adjust_size_from_wheel(QWheelEvent *event) {
        const int angle = event->angleDelta().y();
        const double steps = angle != 0 ? angle / 120.0 : event->pixelDelta().y() / 40.0;
        if (steps == 0.0 || shape_drag_ || text_drag_) {
            event->ignore();
            return;
        }
        if (!press_position_ && tool_ != Tool::eraser && tool_ != Tool::text) {
            if (const auto hovered = annotation_at(event->position())) {
                select(hovered);
            }
        }
        event->accept();
        wheel_steps_ += steps;
        const double complete = std::trunc(wheel_steps_);
        wheel_steps_ -= complete;
        if (complete == 0.0) {
            return;
        }
        if (tool_ == Tool::text) {
            resize_text(event->position(), complete);
        } else {
            const auto width = qBound(double(minimum_line_width), current_width() + complete, double(maximum_line_width));
            set_width(static_cast<int>(width));
        }
    }

    void resize_text(const QPointF &position, double steps) {
        const auto adjusted_size = [this, steps](int size) {
            return static_cast<int>(qBound(double(text_size_.minimum()), size + steps * text_size_.singleStep(),
                                           double(text_size_.maximum())));
        };
        const auto index = text_anchor_ ? std::nullopt : annotation_at(position);
        if (!index) {
            text_size_.setValue(adjusted_size(text_size_.value()));
            return;
        }
        auto &stroke = strokes_[*index];
        const auto size = adjusted_size(stroke.font.pixelSize());
        if (size != stroke.font.pixelSize()) {
            auto before = stroke;
            stroke.font.setPixelSize(size);
            record_edit(*index, std::move(before));
            refresh_controls();
            update_canvas();
        }
    }

    void begin_stroke() {
        selected_.reset();
        wheel_steps_ = 0.0;
        const int width = current_width();
        drawing_ = true;
        strokes_.push_back({tool_, color_, width, {to_image(*press_position_)}});
        refresh_controls();
        refresh_pointer();
    }

    QImage image_;
    TextInputFrame *text_frame_;
    QPlainTextEdit *text_input_;
    QSpinBox &text_size_;
    std::optional<QPointF> text_anchor_;
    std::optional<TextDrag> text_drag_;
    bool choosing_color_ = false;
    QFont text_font_;
    std::function<void(AnnotationControls)> show_controls_;
    std::function<void()> redraw_;
    bool fill_canvas_;
    std::vector<Stroke> strokes_;
    std::vector<HistoryAction> history_;
    std::size_t applied_edits_ = 0;
    std::optional<std::size_t> selected_;
    std::optional<QPointF> press_position_;
    std::optional<ShapeDrag> shape_drag_;
    Tool tool_ = Tool::pen;
    QColor color_{"#e14346"};
    int width_ = default_line_width;
    int eraser_width_ = default_eraser_width;
    double wheel_steps_ = 0.0;
    bool drawing_ = false;
    std::optional<QPointF> pointer_position_;
    BrushCursor brush_cursor_;
};

} // namespace

ImagePreview::ImagePreview(const QImage &image, QWidget *parent) : QWidget(parent), image_(image) {
    setAccessibleName(tr("图片预览"));
    const auto update_appearance = [this] {
        const auto colors = DesktopTheme::instance().colors(*this);
        set_canvas_colors(colors.preview_canvas, colors.border, colors.muted);
    };
    update_appearance();
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, update_appearance);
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
    const bool changed = other.zoom_ != zoom_;
    other.zoom_ = zoom_;
    other.center_ = center_;
    other.update();
    if (changed) {
        emit other.zoom_changed(zoom_);
    }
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
    auto area = contentsRect().size();
    if (linked_ && linked_->isVisible()) {
        area = area.boundedTo(linked_->contentsRect().size());
    }
    QRectF viewport{QPointF(), QSizeF(area)};
    viewport.moveCenter(QRectF(contentsRect()).center());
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
    const bool changed = zoom_ != zoom;
    zoom_ = zoom;
    center_ = bounded_center(center, image_size(zoom));
    if (linked_) {
        const bool linked_changed = linked_->zoom_ != zoom;
        linked_->zoom_ = zoom_;
        linked_->center_ = center_;
        linked_->update();
        if (linked_changed) {
            emit linked_->zoom_changed(zoom);
        }
    }
    update();
    if (changed) {
        emit zoom_changed(zoom);
    }
}

void ImagePreview::set_canvas_colors(const QColor &background, const QColor &border, const QColor &hint) {
    canvas_background_ = background;
    canvas_border_ = border;
    empty_hint_ = hint;
    update();
}

void ImagePreview::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    if (canvas_border_.isValid()) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(canvas_border_);
        painter.setBrush(canvas_background_);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
    } else {
        painter.fillRect(rect(), canvas_background_);
    }
    if (image_.isNull()) {
        painter.setPen(empty_hint_);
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

void close_all_pinned_images() {
    const auto windows = QApplication::topLevelWidgets();
    for (auto *window : windows) {
        if (auto *pin = dynamic_cast<PinnedImage *>(window)) {
            pin->close();
        }
    }
}

void set_pinned_image_glow(bool enabled) {
    for (auto *window : QApplication::topLevelWidgets()) {
        if (auto *pin = dynamic_cast<PinnedImage *>(window)) {
            pin->set_glow(enabled);
        }
    }
}

namespace {

struct AnnotationWidgets {
    DesktopToolbar *toolbar;
    AnnotationCanvas *canvas;
};

enum class AnnotationMode { window, capture, pin };

AnnotationWidgets create_annotation_widgets(QWidget &editor, const QImage &image, AnnotationMode mode,
                                             std::function<void(QImage)> finished, std::function<void()> redraw = {}) {
    const bool inline_editor = mode != AnnotationMode::window;
    const Qt::WindowFlags toolbar_flags = mode == AnnotationMode::pin
        ? Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint : Qt::WindowFlags{};
    auto *toolbar = new DesktopToolbar(&editor, toolbar_flags);
    toolbar->setObjectName(mode == AnnotationMode::pin ? "pinAnnotationToolbar" :
                           mode == AnnotationMode::capture ? "captureAnnotationToolbar" : "imageEditToolbar");
    auto &tool_group = toolbar->add_group();
    auto *tools = new QButtonGroup(toolbar);
    tools->setObjectName("annotationTools");
    const auto add_tool = [&](Tool tool, ToolbarIcon icon, const QString &label) {
        auto *button = toolbar->add_button(tool_group, icon, label);
        button->setCheckable(true);
        tools->addButton(button, static_cast<int>(tool));
        return button;
    };
    add_tool(Tool::pen, ToolbarIcon::pen, QObject::tr("画笔"))->setChecked(true);
    add_tool(Tool::rectangle, ToolbarIcon::rectangle, QObject::tr("矩形"));
    add_tool(Tool::arrow, ToolbarIcon::arrow, QObject::tr("箭头"));
    add_tool(Tool::text, ToolbarIcon::text, QObject::tr("文本"));
    add_tool(Tool::eraser, ToolbarIcon::eraser, QObject::tr("橡皮擦"));

    auto &parameters = toolbar->add_group();
    auto *color_button = toolbar->add_button(parameters, ToolbarIcon::color, QObject::tr("颜色"));
    color_button->setFocusPolicy(Qt::TabFocus);
    auto *width = new QSlider(Qt::Horizontal, toolbar);
    width->setObjectName("annotationWidth");
    width->setRange(minimum_line_width, maximum_line_width);
    width->setPageStep(5);
    width->setFixedWidth(68);
    width->setAccessibleName(QObject::tr("线宽"));
    auto *width_value = new QLabel(toolbar);
    width_value->setMinimumWidth(width_value->fontMetrics().horizontalAdvance("64 px"));
    auto *width_label = new QLabel(QObject::tr("线宽"), toolbar);
    width_label->setBuddy(width);
    auto &history = toolbar->add_group();
    auto *undo = toolbar->add_button(history, ToolbarIcon::undo, QObject::tr("撤销"));
    auto *redo = toolbar->add_button(history, ToolbarIcon::redo, QObject::tr("重做"));
    undo->setToolTip(QObject::tr("撤销（Ctrl+Z）"));
    redo->setToolTip(QObject::tr("重做（Ctrl+Y）"));
    auto *font = new QComboBox(toolbar);
    font->setObjectName("imageTextFont");
    font->setAccessibleName(QObject::tr("字体"));
    font->setToolTip(QObject::tr("字体"));
    font->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    font->addItem(QObject::tr("微软雅黑"), QStringLiteral("Microsoft YaHei"));
    font->addItem(QObject::tr("宋体"), QStringLiteral("SimSun"));
    font->addItem(QObject::tr("黑体"), QStringLiteral("SimHei"));
    font->addItem(QObject::tr("楷体"), QStringLiteral("KaiTi"));
    font->addItem("Arial", QStringLiteral("Arial"));
    font->addItem("Times New Roman", QStringLiteral("Times New Roman"));
    font->addItem("Segoe UI", QStringLiteral("Segoe UI"));
    font->addItem("Consolas", QStringLiteral("Consolas"));
    auto *font_size = new QSpinBox(toolbar);
    font_size->setObjectName("imageTextSize");
    font_size->setAccessibleName(QObject::tr("字号"));
    font_size->setToolTip(QObject::tr("字号，也可在图片或输入框上滚动"));
    font_size->setRange(6, 256);
    font_size->setSingleStep(2);
    font_size->setValue(28);
    font_size->setButtonSymbols(QAbstractSpinBox::NoButtons);
    font_size->setFixedWidth(64);
    font_size->setSuffix(" px");
    auto *canvas = new AnnotationCanvas(image, editor, inline_editor, mode == AnnotationMode::pin, *font_size,
                                       [width, width_value, width_label, color_button, undo, redo](AnnotationControls controls) {
        const QSignalBlocker blocked(width);
        width->setValue(controls.width);
        width_value->setText(QObject::tr("%1 px").arg(controls.width));
        width_label->setText(controls.erasing ? QObject::tr("大小") : QObject::tr("线宽"));
        width->setToolTip(controls.erasing ? QObject::tr("调整橡皮擦大小，也可在画布上滚动") :
                          controls.selected ? QObject::tr("调整选中图形的线宽") : QObject::tr("调整绘制线宽，也可在画布上滚动"));
        color_button->setEnabled(!controls.erasing);
        undo->setEnabled(controls.can_undo);
        redo->setEnabled(controls.can_redo);
    }, std::move(redraw));
    canvas->setObjectName("annotationCanvas");
    QObject::connect(width, &QSlider::valueChanged, canvas, &AnnotationCanvas::set_width);
    DesktopToolbar::show_color(*color_button, canvas->color());
    const auto apply_font = [canvas, font, font_size] {
        canvas->set_text_font(font->currentData().toString(), font_size->value());
    };
    QObject::connect(font, &QComboBox::currentIndexChanged, canvas, apply_font);
    QObject::connect(font_size, &QSpinBox::valueChanged, canvas, apply_font);
    apply_font();
    const QList<QWidget *> stroke_controls{width_label, width, width_value};
    const QList<QWidget *> text_controls{font, font_size};
    const auto position_toolbar = [toolbar, canvas, mode] {
        if (mode == AnnotationMode::pin) {
            // Keep the toolbar clear of the pin's glow as well as the image.
            const auto *pin = canvas->window();
            position_capture_toolbar(*toolbar, QRect(pin->pos(), pin->size()));
        } else if (mode == AnnotationMode::capture) {
            position_capture_toolbar(*toolbar, QRect(canvas->mapToGlobal(QPoint()), canvas->size()));
        } else {
            toolbar->fit_width(toolbar->window()->screen()->availableGeometry().width());
        }
    };
    QObject::connect(tools, &QButtonGroup::idClicked, canvas,
                     [canvas, position_toolbar, stroke_controls, text_controls](int index) {
        const auto tool = static_cast<Tool>(index);
        canvas->set_tool(tool);
        for (auto *control : stroke_controls) {
            control->setVisible(tool != Tool::text);
        }
        for (auto *control : text_controls) {
            control->setVisible(tool == Tool::text);
        }
        position_toolbar();
    });
    QObject::connect(color_button, &QPushButton::clicked, canvas, [canvas, color_button] {
        canvas->choose_color();
        DesktopToolbar::show_color(*color_button, canvas->color());
    });
    for (auto *control : stroke_controls) {
        parameters.addWidget(control);
    }
    for (auto *control : text_controls) {
        parameters.addWidget(control);
        control->hide();
    }
    QObject::connect(undo, &QPushButton::clicked, canvas, &AnnotationCanvas::undo);
    QObject::connect(redo, &QPushButton::clicked, canvas, &AnnotationCanvas::redo);
    const auto finish = [&editor, toolbar, finished = std::move(finished)](QImage result) {
        toolbar->hide();
        editor.close();
        finished(std::move(result));
    };
    const auto cancel = [canvas, finish] {
        canvas->discard_text();
        finish({});
    };
    auto &actions = toolbar->add_group();
    if (inline_editor) {
        auto *cancel_button = toolbar->add_button(actions, ToolbarIcon::close, QObject::tr("取消"));
        QObject::connect(cancel_button, &QPushButton::clicked, &editor, cancel);
    } else {
        auto *copy = toolbar->add_button(actions, ToolbarIcon::copy, QObject::tr("复制"));
        QObject::connect(copy, &QPushButton::clicked, &editor, [canvas] {
            canvas->commit_text();
            QApplication::clipboard()->setImage(canvas->rendered());
        });
    }
    auto *done = toolbar->add_button(actions, ToolbarIcon::done, QObject::tr("完成编辑"), true, true);
    QObject::connect(done, &QPushButton::clicked, &editor, [canvas, finish] {
        canvas->commit_text();
        finish(canvas->rendered());
    });
    const auto bind_shortcuts = [&](QWidget &scope) {
        new QShortcut(QKeySequence::Undo, &scope, [canvas] { canvas->undo(); }, Qt::WidgetWithChildrenShortcut);
        new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Y)), &scope,
                      [canvas] { canvas->redo(); }, Qt::WidgetWithChildrenShortcut);
        new QShortcut(QKeySequence(Qt::Key_Escape), &scope, cancel, Qt::WidgetWithChildrenShortcut);
    };
    bind_shortcuts(editor);
    if (toolbar->isWindow()) {
        bind_shortcuts(*toolbar);
    }
    if (canvas->text_frame().isWindow()) {
        bind_shortcuts(canvas->text_frame());
    }
    return {toolbar, canvas};
}

void PinnedImage::begin_annotation() {
    settle_current_zoom();
    const auto original_frame = contentsRect().translated(pos());
    auto *editor = new QWidget(this);
    editor->setAttribute(Qt::WA_DeleteOnClose);
    editor->setAttribute(Qt::WA_NoMousePropagation);
    editor->setFocusPolicy(Qt::StrongFocus);
    editor->setGeometry(contentsRect());
    const auto widgets = create_annotation_widgets(*editor, image_, AnnotationMode::pin, [this, original_frame](QImage result) {
        annotation_ = nullptr;
        annotation_canvas_ = nullptr;
        if (!result.isNull()) {
            image_ = std::move(result);
        }
        close_shortcut_->setEnabled(true);
        activateWindow();
        place_frame(original_frame, glow_bounds(original_frame));
    }, [this] { refresh_frame(); });
    annotation_ = editor;
    annotation_canvas_ = widgets.canvas;
    close_shortcut_->setEnabled(false);
    const auto space = screen()->availableGeometry();
    auto image_frame = original_frame;
    position_capture_toolbar(*widgets.toolbar, glow_bounds(image_frame));
    if (widgets.toolbar->geometry().intersects(glow_bounds(image_frame))) {
        // Leave a row for the toolbar when the pin fills most of the screen.
        const int margin = glow_enabled_ ? glow_width : 0;
        const int gap = 12;
        const auto room = space.adjusted(margin, margin, -margin, -margin - gap - widgets.toolbar->height());
        if (room.isValid()) {
            const auto size = image_frame.size().boundedTo(image_frame.size().scaled(room.size(), Qt::KeepAspectRatio))
                .expandedTo(QSize(1, 1));
            image_frame = QRect(QPoint(qBound(room.left(), image_frame.left(), room.right() - size.width() + 1),
                                       qBound(room.top(), image_frame.top(), room.bottom() - size.height() + 1)), size);
            position_capture_toolbar(*widgets.toolbar, glow_bounds(image_frame));
        }
    }
    editor->resize(image_frame.size());
    widgets.canvas->setGeometry(editor->rect());
    widgets.toolbar->setAttribute(Qt::WA_ShowWithoutActivating);
    editor->show();
    widgets.toolbar->show();
    editor->setFocus();
    place_frame(image_frame, glow_bounds(image_frame));
}

void PinnedImage::draw_annotation(QPainter &painter, const QRect &content) const {
    // Windows layered pins own the presentation, so paint the editor into the same frame.
    painter.save();
    painter.setClipRect(content);
    painter.translate(content.topLeft());
    annotation_canvas_->draw(painter);
    painter.restore();
}

} // namespace

void open_annotation_window(const QImage &image, QWidget *parent, std::function<void(QImage)> complete) {
    auto *window = new QWidget(parent, Qt::Window);
    window->setAttribute(Qt::WA_DeleteOnClose);
    if (parent) {
        window->setWindowModality(Qt::WindowModal);
    }
    window->setWindowTitle(QObject::tr("AkOCR 图片编辑"));
    const auto widgets = create_annotation_widgets(*window, image, AnnotationMode::window, [complete = std::move(complete)](QImage result) {
        if (!result.isNull()) {
            complete(std::move(result));
        }
    });
    auto *layout = new QVBoxLayout(window);
    widgets.toolbar->fit_width(window->screen()->availableGeometry().width());
    layout->addWidget(widgets.toolbar);
    layout->addWidget(widgets.canvas, 1);
    window->resize(qBound(420, image.width() + 20, 980), qBound(280, image.height() + 58, 690));
    window->show();
}

QWidget *open_capture_annotation(QWidget &overlay, const QRect &selection, const QImage &image,
                                 std::function<void(QImage)> finished) {
    auto *editor = new QWidget(&overlay);
    editor->setObjectName("captureAnnotation");
    editor->setAttribute(Qt::WA_DeleteOnClose);
    editor->setAttribute(Qt::WA_NoMousePropagation);
    editor->setFocusPolicy(Qt::StrongFocus);
    editor->setGeometry(overlay.rect());
    const auto widgets = create_annotation_widgets(*editor, image, AnnotationMode::capture, std::move(finished));
    widgets.canvas->setGeometry(selection);
    // Draw the selection border over the canvas so every side stays visible while editing.
    auto *border = new QWidget(editor);
    border->setObjectName("captureAnnotationBorder");
    border->setAttribute(Qt::WA_TransparentForMouseEvents);
    border->setAttribute(Qt::WA_StyledBackground);
    const auto update_border = [border, editor] {
        const auto color = DesktopTheme::instance().colors(*editor).accent.name();
        border->setStyleSheet(QStringLiteral(
            "QWidget#captureAnnotationBorder { background: transparent; border: 2px solid %1; }").arg(color));
    };
    update_border();
    QObject::connect(&DesktopTheme::instance(), &DesktopTheme::changed, border, update_border);
    border->setGeometry(selection);
    position_capture_toolbar(*widgets.toolbar, QRect(overlay.mapToGlobal(selection.topLeft()), selection.size()));
    widgets.toolbar->raise();
    editor->show();
    editor->setFocus();
    return editor;
}
