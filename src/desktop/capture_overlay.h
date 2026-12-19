#pragma once

#include <QImage>
#include <QList>
#include <QWidget>

class QScreen;
class CaptureColorPicker;
class CapturePanel;
enum class CaptureColorFormat;
enum class DesktopTask;

class CaptureOverlay final : public QWidget {
    Q_OBJECT

public:
    CaptureOverlay(QScreen &screen, QImage screenshot, CaptureColorFormat color_format,
                   const QList<QRect> &window_frames = {});
    void clear_selection();
    bool copy_color() const;

signals:
    void selection_started();
    void dismissed();
    void saving_changed(bool saving);
    void color_copy_requested();
    void task_requested(DesktopTask task, const QImage &image);

private:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

    enum class Drag { none, window, select, resize, move };
    Qt::Edges resize_edges_at(const QPoint &position) const;
    void update_cursor(const QPoint &position);
    void update_selection(const QPoint &position);
    void update_window_preview(const QPointF &position);
    QRect logical_area(const QRect &pixels) const;
    void update_color_picker(const QPointF &position);
    QPoint capture_pixel(const QPointF &position) const;
    QRect selection_pixels() const;
    void show_selection_actions();
    void annotate_selection();

    QImage screenshot_;
    QImage annotated_screenshot_;
    QList<QRect> window_frames_;
    QRect window_preview_pixels_;
    QRect window_selection_pixels_;
    QRect selection_;
    QRect previous_selection_;
    QPoint anchor_;
    Qt::Edges resize_edges_;
    Drag drag_ = Drag::none;
    CaptureColorPicker *color_picker_;
    CapturePanel *panel_ = nullptr;
    QWidget *annotation_ = nullptr;
};
