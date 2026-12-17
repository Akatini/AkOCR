#pragma once

#include <QWidget>

#include "result_window.h"

class ImagePreview;
class QImage;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QSplitter;
class QVBoxLayout;
enum class DesktopTask;

class ImageSelectionWindow final : public QWidget {
    Q_OBJECT

public:
    ImageSelectionWindow();
    void load_image(const QString &path);
    void set_processing(bool processing);
    void show_result(const QString &title, const QString &text, const QImage &translated, qsizetype skipped);
    void show_busy();

signals:
    void task_requested(DesktopTask task, const QImage &image);

private:
    void choose_file();
    void clear_result();

    ImagePreview *preview_;
    QPushButton *choose_;
    QLabel *filename_;
    QLabel *status_;
    QWidget *actions_;
    QSplitter *splitter_;
    QWidget *result_;
    QHBoxLayout *header_;
    QHBoxLayout *status_row_;
    QVBoxLayout *result_layout_;
    ResultView result_view_;
    bool processing_ = false;
};
