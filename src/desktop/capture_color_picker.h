#pragma once

#include <QColor>
#include <QImage>
#include <QWidget>

class QLabel;
enum class CaptureColorFormat;

class CaptureColorPicker final : public QWidget {
public:
    CaptureColorPicker(CaptureColorFormat format, QWidget *parent);
    void show_sample(QImage magnified, const QPoint &coordinates, const QPoint &cursor, const QRect &toolbar);
    void copy_color() const;

    static QSize sample_size();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void apply_appearance();

    CaptureColorFormat format_;
    QImage magnified_;
    QColor color_;
    QString color_text_;
    QLabel *coordinates_label_;
    QLabel *color_label_;
};
