#include "result_window.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

void show_text_result(const QString &title, const QString &text, bool activate) {
    auto *window = new QDialog;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    window->setWindowTitle(title);
    auto *layout = new QVBoxLayout(window);
    auto *content = new QPlainTextEdit(text, window);
    content->setReadOnly(true);
    layout->addWidget(content);
    auto *footer = new QHBoxLayout;
    footer->addStretch();
    auto *copy = new QPushButton(QObject::tr("复制文字"), window);
    QObject::connect(copy, &QPushButton::clicked, window, [text, copy] {
        QApplication::clipboard()->setText(text);
        copy->setText(QObject::tr("已复制"));
    });
    footer->addWidget(copy);
    auto *close = new QPushButton(QObject::tr("关闭"), window);
    QObject::connect(close, &QPushButton::clicked, window, &QDialog::close);
    footer->addWidget(close);
    layout->addLayout(footer);
    window->resize(540, 330);
    window->show();
}
