#include "result_window.h"

#include "image_windows.h"
#include "zoomable_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference, const QString &image_label) {
    ResultView view;
    const bool has_image = !translated.isNull();
    int original_tab = -1;
    ZoomableTextEdit *transcript = nullptr;
    if (!has_image || !text.isEmpty() || !reference) {
        transcript = new ZoomableTextEdit(text, &parent);
        transcript->setReadOnly(true);
        view.content = transcript;
    }
    if (has_image) {
        auto *preview = new ImagePreview(translated, &parent);
        view.content = preview;
        if (reference) {
            reference->link_view(*preview);
        }
        if (transcript) {
            auto *pages = new QStackedWidget(&parent);
            pages->addWidget(preview);
            pages->addWidget(transcript);
            auto *tabs = new QTabBar(&parent);
            tabs->setDrawBase(false);
            tabs->setExpanding(false);
            tabs->addTab(image_label.isEmpty() ? QObject::tr("译图") : image_label);
            if (!reference) {
                original_tab = tabs->addTab(QObject::tr("原图"));
            }
            view.text_tab = tabs->addTab(QObject::tr("译文"));
            QObject::connect(tabs, &QTabBar::currentChanged, pages,
                [pages, preview, transcript, original, translated, original_tab, text_tab = view.text_tab](int index) {
                    if (index == text_tab) {
                        pages->setCurrentWidget(transcript);
                    } else {
                        preview->set_image(index == original_tab ? original : translated);
                        pages->setCurrentWidget(preview);
                    }
                });
            view.content = pages;
            view.navigation = tabs;
        }
        if (skipped > 0) {
            view.notice = QObject::tr("%1 处保留原图文字，完整内容见译文。").arg(skipped);
        }
    }
    view.actions = new QWidget(&parent);
    auto *footer = new QHBoxLayout(view.actions);
    footer->setContentsMargins(0, 0, 0, 0);
    footer->addStretch();
    const auto displays_text = [tabs = view.navigation, text_tab = view.text_tab, has_image] {
        return !has_image || (tabs && tabs->currentIndex() == text_tab);
    };
    const auto current_image = [tabs = view.navigation, original_tab, original, translated] {
        return tabs && tabs->currentIndex() == original_tab ? original : translated;
    };
    auto *copy = new QPushButton(view.navigation ? QObject::tr("复制当前项")
                      : (has_image ? QObject::tr("复制图片") : QObject::tr("复制文字")), view.actions);
    QObject::connect(copy, &QPushButton::clicked, view.actions, [text, copy, displays_text, current_image] {
        if (displays_text()) {
            QApplication::clipboard()->setText(text);
        } else {
            QApplication::clipboard()->setImage(current_image());
        }
        copy->setText(QObject::tr("已复制"));
    });
    footer->addWidget(copy);
    if (has_image) {
        auto *pin = new QPushButton(QObject::tr("贴图"), view.actions);
        QObject::connect(pin, &QPushButton::clicked, view.actions, [current_image] {
            pin_desktop_image(current_image(), QCursor::pos());
        });
        footer->addWidget(pin);
        QPushButton *save = nullptr;
        if (!reference) {
            save = new QPushButton(QObject::tr("保存图片"), view.actions);
            QObject::connect(save, &QPushButton::clicked, view.actions, [&parent, current_image] {
                save_desktop_image(parent, current_image());
            });
            footer->addWidget(save);
        }
        if (view.navigation) {
            QObject::connect(view.navigation, &QTabBar::currentChanged, view.actions, [copy, pin, save, displays_text] {
                copy->setText(QObject::tr("复制当前项"));
                pin->setEnabled(!displays_text());
                if (save) {
                    save->setEnabled(!displays_text());
                }
            });
        }
    }
    return view;
}

QDialog *show_image_translation_progress() {
    auto *window = new QDialog;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(QObject::tr("正在生成译图"));
    auto *layout = new QVBoxLayout(window);
    auto *status = new QWidget(window);
    auto *status_layout = new QVBoxLayout(status);
    status_layout->addWidget(new QLabel(QObject::tr("正在识别并翻译截图…"), status));
    auto *progress = new QProgressBar(status);
    progress->setRange(0, 0);
    progress->setTextVisible(false);
    status_layout->addWidget(progress);
    layout->addWidget(status);
    window->resize(350, window->sizeHint().height());
    window->show();
    window->raise();
    window->activateWindow();
    return window;
}

void show_result(const QString &title, const QString &text, bool activate,
                 const QImage &original, const QImage &translated, qsizetype skipped, QDialog *window) {
    QVBoxLayout *layout;
    if (window) {
        layout = static_cast<QVBoxLayout *>(window->layout());
        if (auto *status = layout->takeAt(0)) {
            delete status->widget();
            delete status;
        }
    } else {
        window = new QDialog;
        window->setAttribute(Qt::WA_DeleteOnClose);
        layout = new QVBoxLayout(window);
    }
    window->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    window->setWindowTitle(title);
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
    if (activate) {
        if (window->isMinimized()) {
            window->showNormal();
        }
        window->raise();
        window->activateWindow();
    }
}
