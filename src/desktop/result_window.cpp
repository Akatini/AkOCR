#include "result_window.h"

#include "image_windows.h"
#include "zoomable_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

QWidget *create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                            qsizetype skipped, QPushButton *close) {
    auto *view = new QWidget(&parent);
    auto *layout = new QVBoxLayout(view);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *content = new ZoomableTextEdit(text, view);
    content->setReadOnly(true);
    QTabWidget *tabs = nullptr;
    if (!translated.isNull()) {
        tabs = new QTabWidget(view);
        tabs->addTab(new ImagePreview(translated), QObject::tr("译图"));
        tabs->addTab(new ImagePreview(original), QObject::tr("原图"));
        tabs->addTab(content, QObject::tr("译文"));
        layout->addWidget(tabs);
        if (skipped > 0) {
            layout->addWidget(new QLabel(QObject::tr("%1 处保留原图文字，完整内容见译文。").arg(skipped), view));
        }
    } else {
        layout->addWidget(content);
    }
    auto *footer = new QHBoxLayout;
    footer->addStretch();
    auto *copy = new QPushButton(tabs ? QObject::tr("复制当前项") : QObject::tr("复制文字"), view);
    QObject::connect(copy, &QPushButton::clicked, view, [tabs, text, original, translated, copy] {
        if (tabs && tabs->currentIndex() < 2) {
            QApplication::clipboard()->setImage(tabs->currentIndex() == 0 ? translated : original);
        } else {
            QApplication::clipboard()->setText(text);
        }
        copy->setText(QObject::tr("已复制"));
    });
    footer->addWidget(copy);
    if (tabs) {
        auto *pin = new QPushButton(QObject::tr("贴图"), view);
        QObject::connect(pin, &QPushButton::clicked, view, [tabs, original, translated] {
            pin_desktop_image(tabs->currentIndex() == 0 ? translated : original, QCursor::pos());
        });
        auto *save = new QPushButton(QObject::tr("保存图片"), view);
        QObject::connect(save, &QPushButton::clicked, view, [view, tabs, original, translated] {
            save_desktop_image(*view, tabs->currentIndex() == 0 ? translated : original);
        });
        footer->addWidget(pin);
        footer->addWidget(save);
        QObject::connect(tabs, &QTabWidget::currentChanged, view, [copy, pin, save](int index) {
            copy->setText(QObject::tr("复制当前项"));
            pin->setEnabled(index < 2);
            save->setEnabled(index < 2);
        });
    }
    if (close) {
        footer->addWidget(close);
    }
    layout->addLayout(footer);
    return view;
}

void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original, const QImage &translated, qsizetype skipped) {
    auto *window = new QDialog;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    window->setWindowTitle(title);
    auto *layout = new QVBoxLayout(window);
    auto *close = new QPushButton(QObject::tr("关闭"), window);
    QObject::connect(close, &QPushButton::clicked, window, &QDialog::close);
    layout->addWidget(create_result_view(*window, text, original, translated, skipped, close));
    window->resize(translated.isNull() ? QSize(540, 330) : QSize(720, 510));
    window->show();
}
