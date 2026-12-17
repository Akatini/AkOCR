#pragma once

#include <QImage>
#include <QString>

class ImagePreview;
class QWidget;

struct ResultView {
    QWidget *content = nullptr;
    QWidget *navigation = nullptr;
    QWidget *actions = nullptr;
    QString notice;
};

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference = nullptr);
void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original = {}, const QImage &translated = {}, qsizetype skipped = 0);
