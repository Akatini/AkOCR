#pragma once

#include <QImage>
#include "desktop_toolbar.h"
#include <array>

class QLabel;
class QPushButton;
struct TaskAvailability;
enum class DesktopTask;

class CapturePanel final : public DesktopToolbar {
    Q_OBJECT

public:
    CapturePanel(QImage image, const QRect &area, QWidget *parent = nullptr);
    const QImage &image() const noexcept { return image_; }
    void set_capture(QImage image, const QRect &area);
    void update_task_availability(const TaskAvailability &availability);

signals:
    void annotation_requested();
    void task_requested(DesktopTask task);
    void dismissed();
    void saving_changed(bool saving);

private:
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void save();
    void copy();
    void pin();

    QImage image_;
    QRect area_;
    QLabel *size_label_;
    std::array<QPushButton *, 3> task_buttons_;
    std::array<QString, 3> task_hints_;
};

void position_capture_toolbar(DesktopToolbar &toolbar, const QRect &area);
