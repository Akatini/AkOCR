#pragma once

#include <QWidget>

#include <cstddef>
#include <vector>

#include "result_window.h"

class ImagePreview;
class QHBoxLayout;
class QLabel;
class QProgressBar;
class QPushButton;
class QShortcut;
class QSplitter;
class QVBoxLayout;

class ImageSelectionWindow final : public QWidget {
    Q_OBJECT

public:
    ImageSelectionWindow();
    void load_image(const QString &path);
    void set_processing(bool processing, const QString &message = {});
    void show_result(const QString &title, const QString &text, const QImage &translated, qsizetype skipped);
    void show_busy();

signals:
    void task_requested(DesktopTask task, const QImage &image);

private:
    void choose_file();
    void paste_image();
    void set_reference(QImage image, const QString &name, const QString &source_path = {});
    void annotate();
    void stage_draft();
    void discard_result();
    void apply_reference_version(const QString &message);
    void update_reference_actions();
    void display_result(const QString &title, const QString &text, bool show_text);
    void clear_result();

    ImagePreview *preview_;
    QPushButton *choose_;
    QPushButton *paste_;
    QLabel *filename_;
    QLabel *status_;
    QProgressBar *progress_;
    QWidget *actions_;
    QPushButton *discard_;
    QPushButton *stage_;
    QShortcut *undo_stage_;
    QShortcut *redo_stage_;
    QSplitter *splitter_;
    QWidget *result_;
    QHBoxLayout *header_;
    QHBoxLayout *status_row_;
    QVBoxLayout *result_layout_;
    ResultView result_view_;
    std::vector<QImage> reference_versions_;
    std::size_t reference_index_ = 0;
    QString save_suggestion_;
    QImage draft_;
    QString draft_label_;
    qsizetype draft_skipped_ = 0;
    bool processing_ = false;
};
