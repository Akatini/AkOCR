#pragma once

#include <QImage>
#include <QString>

void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original = {}, const QImage &translated = {}, qsizetype skipped = 0);
