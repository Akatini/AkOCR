#pragma once

#include <QDialog>

#include <functional>

class YamlEditorDialog final : public QDialog {
public:
    YamlEditorDialog(const QString &title, const QString &destination, const QString &text,
                     std::function<void(const QString &)> save, QWidget *parent,
                     std::function<QString(const QString &)> reset, const QString &reset_hint);
};
