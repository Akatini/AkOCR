#pragma once

#include <QList>
#include <QWidget>

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "result_window.h"
#include "task_availability.h"

class ImagePreview;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QShortcut;
class QSplitter;
class QVBoxLayout;
enum class ToolbarIcon;

class ImageSelectionWindow final : public QWidget {
    Q_OBJECT

public:
    ImageSelectionWindow();
    void load_image(const QString &path);
    void begin_task(DesktopTask task);
    void show_result(DesktopTask task, const QString &title, const QString &text, const QImage &translated,
                     qsizetype skipped, bool failed = false);
    void show_busy();
    void update_task_availability(const TaskAvailability &availability);

signals:
    void task_requested(DesktopTask task, const QImage &image);

private:
    struct TaskResult {
        QString title;
        QString text;
        QImage image;
        qsizetype skipped = 0;
        bool failed = false;
    };

    void choose_file();
    void showEvent(QShowEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paste_image();
    void set_reference(QImage image, const QString &name, const QString &source_path = {});
    void annotate();
    void stage_draft();
    void discard_result();
    void apply_reference_version(const QString &message);
    void update_reference_actions();
    void select_task(DesktopTask task);
    void request_selected_task();
    void display_result();
    void clear_result();
    void apply_appearance();
    void apply_result_appearance();
    void update_file_label();
    void undo_reference();
    void redo_reference();
    void reset_results();
    const QImage &visible_draft() const;

    ImagePreview *preview_;
    QPushButton *choose_;
    QPushButton *paste_;
    QLabel *filename_;
    QLabel *status_;
    QLabel *result_title_;
    QPushButton *zoom_reset_;
    QWidget *progress_;
    QLabel *progress_label_;
    QWidget *actions_;
    QPushButton *discard_;
    QPushButton *stage_;
    QPushButton *undo_button_;
    QPushButton *redo_button_;
    QPushButton *annotation_button_;
    QShortcut *undo_stage_;
    QShortcut *redo_stage_;
    QSplitter *splitter_;
    QWidget *result_;
    QHBoxLayout *result_actions_;
    QVBoxLayout *result_layout_;
    ResultView result_view_;
    std::vector<QImage> reference_versions_;
    std::size_t reference_index_ = 0;
    QString save_suggestion_;
    QString file_name_;
    QList<std::pair<QPushButton *, ToolbarIcon>> action_icons_;
    std::array<QPushButton *, 3> task_buttons_;
    TaskAvailability availability_;
    std::array<std::optional<TaskResult>, 3> task_results_;
    std::optional<DesktopTask> selected_task_;
    std::optional<DesktopTask> running_task_;
    QImage annotation_;
    bool showing_annotation_ = false;
};
