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
    void clear_selection();

signals:
    void selection_started();
    void dismissed();
    void saving_changed(bool saving);
    void task_requested(DesktopTask task, const QImage &image);

private:
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

    enum class Drag { none, select, resize, move };
    Qt::Edges resize_edges_at(const QPoint &position) const;
    void update_cursor(const QPoint &position);
    void update_selection(const QPoint &position);
    QRect selection_pixels() const;
    void show_selection_actions();
    void annotate_selection();

    QImage screenshot_;
    QImage annotated_screenshot_;
    QRect selection_;
    QRect previous_selection_;
    QPoint anchor_;
    Qt::Edges resize_edges_;
    Drag drag_ = Drag::none;
    CapturePanel *panel_ = nullptr;
    QWidget *annotation_ = nullptr;
};
