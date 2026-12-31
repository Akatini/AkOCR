#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QTimer>
#include <QWidget>

class QScreen;

class DesktopMagnifier final : public QWidget {
public:
    static constexpr int zoom_factor = 4;

    explicit DesktopMagnifier(QWidget *parent = nullptr);

    void begin();
    void end();
    void refresh();
    bool active() const { return isVisible(); }

    // 以下接口供回归测试读取当前取样。
    const QImage &sample() const noexcept { return sample_; }
    QPoint sampled_pixel() const noexcept { return sampled_pixel_; }
    QRect sample_rectangle() const noexcept { return sample_rectangle_; }

private:
    void paintEvent(QPaintEvent *event) override;
    bool refresh_frame();
    QRect lens_rectangle(QScreen &screen, const QPointF &cursor, const QRect &sample) const;

    QTimer refresh_timer_;
    QImage sample_;
    QRect sample_rectangle_;
    QPoint sampled_pixel_;
    QPointF cursor_center_;
};
