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
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference) {
    ResultView view;
    auto *transcript = new ZoomableTextEdit(text, &parent);
    transcript->setReadOnly(true);
    view.content = transcript;
    QTabBar *tabs = nullptr;
    if (!translated.isNull()) {
        auto *pages = new QStackedWidget(&parent);
        auto *preview = new ImagePreview(translated);
        pages->addWidget(preview);
        pages->addWidget(transcript);
        tabs = new QTabBar(&parent);
        tabs->setDrawBase(false);
        tabs->setExpanding(false);
        tabs->addTab(QObject::tr("译图"));
        tabs->addTab(QObject::tr("原图"));
        tabs->addTab(QObject::tr("译文"));
        if (reference) {
            reference->link_view(*preview);
        }
        QObject::connect(tabs, &QTabBar::currentChanged, pages, [pages, preview, transcript, original, translated](int index) {
            if (index == 2) {
                pages->setCurrentWidget(transcript);
            } else {
                preview->set_image(index == 0 ? translated : original);
                pages->setCurrentWidget(preview);
            }
        });
        view.content = pages;
        view.navigation = tabs;
        if (skipped > 0) {
            view.notice = QObject::tr("%1 处保留原图文字，完整内容见译文。").arg(skipped);
        }
    }
    view.actions = new QWidget(&parent);
    auto *footer = new QHBoxLayout(view.actions);
    footer->setContentsMargins(0, 0, 0, 0);
    footer->addStretch();
    auto *copy = new QPushButton(tabs ? QObject::tr("复制当前项") : QObject::tr("复制文字"), view.actions);
    QObject::connect(copy, &QPushButton::clicked, view.actions, [tabs, text, original, translated, copy] {
        if (tabs && tabs->currentIndex() < 2) {
            QApplication::clipboard()->setImage(tabs->currentIndex() == 0 ? translated : original);
        } else {
            QApplication::clipboard()->setText(text);
        }
        copy->setText(QObject::tr("已复制"));
    });
    footer->addWidget(copy);
    if (tabs) {
        auto *pin = new QPushButton(QObject::tr("贴图"), view.actions);
        QObject::connect(pin, &QPushButton::clicked, view.actions, [tabs, original, translated] {
            pin_desktop_image(tabs->currentIndex() == 0 ? translated : original, QCursor::pos());
        });
        auto *save = new QPushButton(QObject::tr("保存图片"), view.actions);
        QObject::connect(save, &QPushButton::clicked, view.actions, [&parent, tabs, original, translated] {
            save_desktop_image(parent, tabs->currentIndex() == 0 ? translated : original);
        });
        footer->addWidget(pin);
        footer->addWidget(save);
        QObject::connect(tabs, &QTabBar::currentChanged, view.actions, [copy, pin, save](int index) {
            copy->setText(QObject::tr("复制当前项"));
            pin->setEnabled(index < 2);
            save->setEnabled(index < 2);
        });
    }
    return view;
}

void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original, const QImage &translated, qsizetype skipped) {
    auto *window = new QDialog;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    window->setWindowTitle(title);
    auto *layout = new QVBoxLayout(window);
    const auto view = create_result_view(*window, text, original, translated, skipped);
    if (view.navigation) {
        layout->addWidget(view.navigation, 0, Qt::AlignLeft);
    }
    layout->addWidget(view.content, 1);
    if (!view.notice.isEmpty()) {
        layout->addWidget(new QLabel(view.notice, window));
    }
    auto *close = new QPushButton(QObject::tr("关闭"), window);
    QObject::connect(close, &QPushButton::clicked, window, &QDialog::close);
    auto *footer = new QHBoxLayout;
    footer->addWidget(view.actions, 1);
    footer->addWidget(close);
    layout->addLayout(footer);
    window->resize(translated.isNull() ? QSize(540, 330) : QSize(720, 510));
    window->show();
}
