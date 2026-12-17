#include "image_selection_window.h"

#include "desktop_jobs.h"
#include "image_windows.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QStringList>
#include <QStyle>
#include <QVBoxLayout>

#include <utility>

ImageSelectionWindow::ImageSelectionWindow() : QWidget(nullptr, Qt::Window) {
    setWindowTitle(tr("ak_ocr 选择图片"));
    resize(880, 560);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    header_ = new QHBoxLayout;
    choose_ = new QPushButton(style()->standardIcon(QStyle::SP_DialogOpenButton), tr("选择图片…"), this);
    choose_->setShortcut(QKeySequence::Open);
    connect(choose_, &QPushButton::clicked, this, &ImageSelectionWindow::choose_file);
    filename_ = new QLabel(this);
    filename_->setTextFormat(Qt::PlainText);
    filename_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    filename_->setWordWrap(true);
    header_->addWidget(choose_);
    header_->addWidget(filename_, 1);
    layout->addLayout(header_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setChildrenCollapsible(false);
    preview_ = new ImagePreview;
    result_ = new QWidget;
    result_layout_ = new QVBoxLayout(result_);
    result_layout_->setContentsMargins(0, 0, 0, 0);
    splitter_->addWidget(preview_);
    splitter_->addWidget(result_);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 1);
    result_->hide();
    layout->addWidget(splitter_, 1);

    status_ = new QLabel(this);
    status_->setObjectName("imageSelectionStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status_->hide();
    status_row_ = new QHBoxLayout;
    status_row_->addWidget(status_, 1);
    layout->addLayout(status_row_);

    actions_ = new QWidget(this);
    auto *toolbar = new QHBoxLayout(actions_);
    toolbar->setContentsMargins(0, 0, 0, 0);
    const auto add_action = [&](const QString &label, auto clicked) {
        auto *button = new QPushButton(label, actions_);
        connect(button, &QPushButton::clicked, this, clicked);
        toolbar->addWidget(button);
    };
    add_action(tr("复制图片"), [this] { QApplication::clipboard()->setImage(preview_->image()); });
    add_action(tr("保存图片"), [this] { save_desktop_image(*this, preview_->image()); });
    add_action(tr("标注"), [this] { open_annotation_window(preview_->image()); });
    add_action(tr("贴图"), [this] { pin_desktop_image(preview_->image(), preview_->mapToGlobal(QPoint())); });
    toolbar->addStretch(1);
    add_action(tr("识别"), [this] { emit task_requested(DesktopTask::recognize, preview_->image()); });
    add_action(tr("翻译"), [this] { emit task_requested(DesktopTask::translate_text, preview_->image()); });
    add_action(tr("译图"), [this] { emit task_requested(DesktopTask::translate_image, preview_->image()); });
    actions_->setEnabled(false);
    layout->addWidget(actions_);
}

void ImageSelectionWindow::choose_file() {
    QStringList extensions;
    for (const auto &format : QImageReader::supportedImageFormats()) {
        extensions << "*." + QString::fromLatin1(format);
    }
    const auto path = QFileDialog::getOpenFileName(this, tr("选择图片"), {},
            tr("图片 (%1);;所有文件 (*)").arg(extensions.join(' ')));
    if (!path.isEmpty()) {
        load_image(path);
    }
}

void ImageSelectionWindow::load_image(const QString &path) {
    if (processing_) {
        return;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    auto image = reader.read();
    if (image.isNull()) {
        status_->setText(tr("无法读取图片。%1").arg(reader.errorString()));
        status_->show();
        return;
    }
    filename_->setText(tr("%1  ·  %2 × %3").arg(QFileInfo(path).fileName()).arg(image.width()).arg(image.height()));
    filename_->setToolTip(QFileInfo(path).absoluteFilePath());
    clear_result();
    preview_->set_image(std::move(image));
    preview_->reset_view();
    status_->hide();
    actions_->setEnabled(true);
}

void ImageSelectionWindow::set_processing(bool processing) {
    processing_ = processing;
    choose_->setEnabled(!processing);
    actions_->setEnabled(!processing && !preview_->image().isNull());
    if (processing) {
        status_->setText(tr("正在处理…"));
        status_->show();
    }
}

void ImageSelectionWindow::show_busy() {
    status_->setText(tr("已有任务正在处理，请完成后再试。"));
    status_->show();
}

void ImageSelectionWindow::show_result(const QString &title, const QString &text, const QImage &translated, qsizetype skipped) {
    const bool first_result = result_->isHidden();
    const auto previous_sizes = splitter_->sizes();
    clear_result();
    set_processing(false);
    result_view_ = create_result_view(*this, text, preview_->image(), translated, skipped, preview_);
    status_->setText(result_view_.notice.isEmpty() ? title : title + "  ·  " + result_view_.notice);
    status_->show();
    if (result_view_.navigation) {
        header_->addWidget(result_view_.navigation);
    }
    status_row_->addWidget(result_view_.actions);
    result_layout_->addWidget(result_view_.content);
    result_->show();
    if (first_result) {
        const int half = splitter_->width() / 2;
        splitter_->setSizes({half, half});
    } else {
        splitter_->setSizes(previous_sizes);
    }
}

void ImageSelectionWindow::clear_result() {
    delete result_view_.actions;
    delete result_view_.navigation;
    delete result_view_.content;
    result_view_ = {};
    result_->hide();
}
