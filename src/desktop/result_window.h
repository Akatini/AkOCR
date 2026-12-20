#pragma once

#include <QImage>
#include <QString>

class ImagePreview;
class DesktopJobs;
class QDialog;
class QPushButton;
class QTabBar;
class QWidget;
enum class DesktopTask;

struct ResultView {
    QWidget *content = nullptr;
    QTabBar *navigation = nullptr;
    QWidget *actions = nullptr;
    QPushButton *copy_button = nullptr;
    QPushButton *pin_button = nullptr;
    int text_tab = -1;
    QString notice;
};

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference = nullptr, const QString &image_label = {});
QString task_progress_title(DesktopTask task);
QString image_translation_failure_message(bool has_text, qsizetype skipped);
QDialog *show_task_progress(DesktopTask task, QDialog *window = nullptr);
QDialog *show_result(const QString &title, const QString &text, bool activate,
                     const QImage &original = {}, const QImage &translated = {}, qsizetype skipped = 0,
                     QDialog *window = nullptr, DesktopJobs *selection_jobs = nullptr);
