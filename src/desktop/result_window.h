#pragma once

#include <QImage>
#include <QString>

class QPushButton;
class QWidget;

QWidget *create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                            qsizetype skipped, QPushButton *close = nullptr);
void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original = {}, const QImage &translated = {}, qsizetype skipped = 0);
