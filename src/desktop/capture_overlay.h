#pragma once

#include <QImage>
#include <QWidget>

class QScreen;
class CapturePanel;
enum class DesktopTask;

class CaptureOverlay final : public QWidget {
    Q_OBJECT

public:
    explicit CaptureOverlay(QScreen &screen, QImage screenshot);

signals:
    void selection_ready();
    void task_requested(DesktopTask task, const QImage &image);

private:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

    enum class Drag { none, select, resize };
    QPoint corner_at(const QPoint &position) const;
    void update_cursor(const QPoint &position);
    void update_selection(const QPoint &position);
    void show_selection_actions();

    QImage screenshot_;
    QRect selection_;
    QRect previous_selection_;
    QPoint anchor_;
    QPoint grabbed_corner_;
    QPoint grab_offset_;
    Drag drag_ = Drag::none;
    CapturePanel *panel_ = nullptr;
};
