#include "result_window.h"

#include "desktop_jobs.h"
#include "image_windows.h"
#include "selection_translation.h"
#include "window_pin_button.h"
#include "zoomable_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

#include <memory>
#include <utility>

ResultView create_result_view(QWidget &parent, const QString &text, const QImage &original, const QImage &translated,
                              qsizetype skipped, ImagePreview *reference, const QString &image_label) {
    ResultView view;
    const bool has_image = !translated.isNull();
    int original_tab = -1;
    ImagePreview *preview = nullptr;
    std::shared_ptr<QImage> translated_image;
    ZoomableTextEdit *transcript = nullptr;
    if (!has_image || !text.isEmpty() || !reference) {
        transcript = new ZoomableTextEdit(text, &parent);
        transcript->setReadOnly(true);
        view.content = transcript;
    }
    if (has_image) {
        preview = new ImagePreview(translated, &parent);
        translated_image = std::make_shared<QImage>(translated);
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
                [pages, preview, transcript, original, translated_image, original_tab, text_tab = view.text_tab](int index) {
                    if (index == text_tab) {
                        pages->setCurrentWidget(transcript);
                    } else {
                        preview->set_image(index == original_tab ? original : *translated_image);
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
    if (!reference) {
        footer->addStretch();
    }
    const auto displays_text = [tabs = view.navigation, text_tab = view.text_tab, has_image] {
        return !has_image || (tabs && tabs->currentIndex() == text_tab);
    };
    auto *copy = new QPushButton(view.navigation ? QObject::tr("复制当前项")
                      : (has_image ? QObject::tr("复制图片") : QObject::tr("复制文字")), view.actions);
    QObject::connect(copy, &QPushButton::clicked, view.actions, [text, copy, displays_text, preview] {
        if (displays_text()) {
            QApplication::clipboard()->setText(text);
        } else {
            QApplication::clipboard()->setImage(preview->image());
        }
        copy->setText(QObject::tr("已复制"));
    });
    view.copy_button = copy;
    footer->addWidget(copy);
    if (has_image) {
        auto *pin = new QPushButton(QObject::tr("贴图"), view.actions);
        QObject::connect(pin, &QPushButton::clicked, view.actions, [preview] {
            pin_desktop_image(preview->image(), QCursor::pos());
        });
        view.pin_button = pin;
        footer->addWidget(pin);
        QPushButton *annotate = nullptr;
        QPushButton *save = nullptr;
        if (!reference) {
            annotate = new QPushButton(QObject::tr("编辑"), view.actions);
            QObject::connect(annotate, &QPushButton::clicked, view.actions, [&parent, preview, copy, translated_image] {
                open_annotation_window(*translated_image, &parent, [preview, copy, translated_image](QImage marked) {
                    *translated_image = std::move(marked);
                    preview->set_image(*translated_image);
                    copy->setText(QObject::tr("复制当前项"));
                });
            });
            footer->addWidget(annotate);
            save = new QPushButton(QObject::tr("保存图片"), view.actions);
            QObject::connect(save, &QPushButton::clicked, view.actions, [&parent, preview] {
                save_desktop_image(parent, preview->image());
            });
            footer->addWidget(save);
        }
        if (view.navigation) {
            QObject::connect(view.navigation, &QTabBar::currentChanged, view.actions,
                             [copy, pin, save, annotate, original_tab, displays_text](int index) {
                copy->setText(QObject::tr("复制当前项"));
                pin->setEnabled(!displays_text());
                if (save) {
                    save->setEnabled(!displays_text());
                    annotate->setEnabled(!displays_text() && index != original_tab);
                }
            });
        }
    }
    return view;
}

QString task_progress_title(DesktopTask task) {
    switch (task) {
    case DesktopTask::recognize: return QObject::tr("正在识别");
    case DesktopTask::translate_text: return QObject::tr("正在翻译");
    case DesktopTask::translate_image: return QObject::tr("正在生成译图");
    }
    return QObject::tr("正在处理");
}

QString image_translation_failure_message(bool has_text, qsizetype skipped) {
    if (skipped > 0) {
        return QObject::tr("%1 处文字未能回贴，未生成译图。").arg(skipped);
    }
    return has_text ? QObject::tr("本次识别到的文字与译文相同，未生成译图。")
                    : QObject::tr("没有识别到可翻译的文字。");
}

namespace {

QWidget *replace_page(QDialog *&window) {
    if (!window || window->isHidden()) {
        window = new QDialog;
        window->setAttribute(Qt::WA_DeleteOnClose);
        new QVBoxLayout(window);
        new WindowPinButton(*window);
    }
    auto *layout = window->layout();
    if (auto *previous = layout->takeAt(0)) {
        delete previous->widget();
        delete previous;
    }
    auto *page = new QWidget(window);
    layout->addWidget(page);
    return page;
}

void present(QDialog &window, bool activate) {
    window.setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    if (activate && window.isMinimized()) {
        window.showNormal();
    } else {
        window.show();
    }
    if (activate) {
        window.raise();
        window.activateWindow();
    }
}

} // namespace

QDialog *show_task_progress(DesktopTask task, QDialog *window) {
    const bool new_window = !window || window->isHidden();
    auto *status = replace_page(window);
    window->setWindowTitle(task_progress_title(task));
    auto *status_layout = new QVBoxLayout(status);
    status_layout->setContentsMargins(0, 0, 0, 0);
    status_layout->addWidget(new QLabel(QObject::tr("关闭此窗口后，任务仍会继续。"), status));
    auto *progress = new QProgressBar(status);
    progress->setRange(0, 0);
    progress->setTextVisible(false);
    status_layout->addWidget(progress);
    if (new_window) {
        window->resize(350, window->sizeHint().height());
    }
    present(*window, true);
    return window;
}

QDialog *show_result(const QString &title, const QString &text, bool activate,
                     const QImage &original, const QImage &translated, qsizetype skipped, QDialog *window,
                     DesktopJobs *selection_jobs) {
    auto *page = replace_page(window);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto view = create_result_view(*page, text, original, translated, skipped);
    if (view.navigation) {
        layout->addWidget(view.navigation, 0, Qt::AlignLeft);
    }
    if (selection_jobs && translated.isNull() && DesktopSettings::load().auto_translate_selection) {
        auto *source = static_cast<QPlainTextEdit *>(view.content);
        auto *splitter = new QSplitter(Qt::Horizontal, page);
        splitter->setChildrenCollapsible(false);
        splitter->addWidget(source);
        const auto prepare = [jobs = QPointer<DesktopJobs>(selection_jobs)](
                                 const DesktopTranslationSettings &options, QObject &context,
                                 SelectionTranslation::ServiceReady ready) {
            if (jobs) {
                jobs->prepare_selection_translation(options, context, std::move(ready));
            } else {
                ready(0, QObject::tr("翻译服务不可用。"));
            }
        };
        auto *translation = new SelectionTranslation(*source, prepare, splitter);
        splitter->addWidget(translation);
        translation->hide();
        splitter->setStretchFactor(0, 1);
        splitter->setStretchFactor(1, 1);
        layout->addWidget(splitter, 1);
    } else {
        layout->addWidget(view.content, 1);
    }
    if (!view.notice.isEmpty()) {
        layout->addWidget(new QLabel(view.notice, page));
    }
    auto *close = new QPushButton(QObject::tr("关闭"), page);
    QObject::connect(close, &QPushButton::clicked, window, &QDialog::close);
    auto *footer = new QHBoxLayout;
    footer->addWidget(view.actions, 1);
    footer->addWidget(close);
    layout->addLayout(footer);
    if (!window->property("hasTaskResult").toBool()) {
        window->resize(translated.isNull() ? QSize(540, 330) : QSize(720, 510));
        window->setProperty("hasTaskResult", true);
    }
    present(*window, activate);
    window->setWindowTitle(title);
    return window;
}
