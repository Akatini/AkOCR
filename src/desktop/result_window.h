#pragma once

#include <QImage>
#include <QString>

class ImagePreview;
class QDialog;
class QTabBar;
class QWidget;

struct ResultView {
    QWidget *content = nullptr;
    QTabBar *navigation = nullptr;
    QWidget *actions = nullptr;
    int text_tab = -1;
    QString notice;
};

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference = nullptr, const QString &image_label = {});
QDialog *show_image_translation_progress();
void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original = {}, const QImage &translated = {}, qsizetype skipped = 0,
                 QDialog *window = nullptr);
