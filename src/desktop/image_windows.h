#pragma once

#include <QImage>
#include <QPointer>
#include <QWidget>

#include <functional>

class ImagePreview final : public QWidget {
    Q_OBJECT

public:
    explicit ImagePreview(const QImage &image = {}, QWidget *parent = nullptr);
    const QImage &image() const noexcept { return image_; }
    void set_image(QImage image);
    void link_view(ImagePreview &other);
    void reset_view();
    QRectF image_rect() const;
    void set_canvas_colors(const QColor &background, const QColor &border, const QColor &hint);

signals:
    void zoom_changed(double zoom);

private:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    QRectF viewport_rect() const;
    QSizeF image_size(double zoom) const;
    QPointF bounded_center(const QPointF &center, const QSizeF &image_size) const;
    void set_view(double zoom, const QPointF &center);

    QImage image_;
    QColor canvas_background_{"#eef3f9"};
    QColor canvas_border_;
    QColor empty_hint_{"#536b85"};
    QPointer<ImagePreview> linked_;
    double zoom_ = 1.0;
    QPointF center_{0.5, 0.5};
    QPointF drag_position_;
    bool dragging_ = false;
};

bool save_desktop_image(QWidget &parent, const QImage &image, const QString &suggested_path = {});
void pin_desktop_image(const QImage &image, QPoint position);
void set_pinned_image_glow(bool enabled);
void close_all_pinned_images();
void open_annotation_window(const QImage &image, QWidget *parent, std::function<void(QImage)> complete);
QWidget *open_capture_annotation(QWidget &overlay, const QRect &selection, const QImage &image,
                                 std::function<void(QImage)> finished);
