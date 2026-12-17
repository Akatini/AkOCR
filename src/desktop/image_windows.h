#pragma once

#include <QImage>
#include <QWidget>

class ImagePreview final : public QWidget {
public:
    explicit ImagePreview(const QImage &image = {}, QWidget *parent = nullptr);
    const QImage &image() const noexcept { return image_; }
    void set_image(QImage image);

private:
    void paintEvent(QPaintEvent *event) override;

    QImage image_;
};

bool save_desktop_image(QWidget &parent, const QImage &image);
void pin_desktop_image(const QImage &image, QPoint position);
void set_pinned_image_glow(bool enabled);
void open_annotation_window(const QImage &image);
