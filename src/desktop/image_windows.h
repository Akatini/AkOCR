#pragma once

#include <QImage>

class QWidget;

void save_desktop_image(QWidget &parent, const QImage &image);
void pin_desktop_image(const QImage &image, QPoint position);
void open_annotation_window(const QImage &image);
