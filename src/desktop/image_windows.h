#pragma once

#include <QImage>

class QWidget;

bool save_desktop_image(QWidget &parent, const QImage &image);
void pin_desktop_image(const QImage &image, QPoint position);
void set_pinned_image_glow(bool enabled);
void open_annotation_window(const QImage &image);
