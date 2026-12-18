#include "image_selection_window.h"

#include "desktop_jobs.h"
#include "image_windows.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStringList>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

#include <utility>

ImageSelectionWindow::ImageSelectionWindow() : QWidget(nullptr, Qt::Window) {
    setWindowTitle(tr("ak_ocr 图片工作台"));
    resize(880, 560);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    header_ = new QHBoxLayout;
    choose_ = new QPushButton(style()->standardIcon(QStyle::SP_DialogOpenButton), tr("选择图片…"), this);
    choose_->setShortcut(QKeySequence::Open);
    connect(choose_, &QPushButton::clicked, this, &ImageSelectionWindow::choose_file);
    paste_ = new QPushButton(tr("粘贴图片"), this);
    paste_->setShortcut(QKeySequence::Paste);
    paste_->setToolTip(tr("粘贴剪贴板中的图片（%1）").arg(paste_->shortcut().toString(QKeySequence::NativeText)));
    connect(paste_, &QPushButton::clicked, this, &ImageSelectionWindow::paste_image);
    filename_ = new QLabel(this);
    filename_->setTextFormat(Qt::PlainText);
    filename_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    filename_->setWordWrap(true);
    header_->addWidget(choose_);
    header_->addWidget(paste_);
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
    progress_ = new QProgressBar(this);
    progress_->setRange(0, 0);
    progress_->setTextVisible(false);
    progress_->setFixedWidth(96);
    progress_->hide();
    status_row_->addWidget(progress_);
    discard_ = new QPushButton(this);
    connect(discard_, &QPushButton::clicked, this, &ImageSelectionWindow::discard_result);
    status_row_->addWidget(discard_);
    stage_ = new QPushButton(tr("暂存到左侧"), this);
    stage_->setToolTip(tr("将右图应用为参考图。Ctrl+Z 撤销，Ctrl+Y 重做。"));
    connect(stage_, &QPushButton::clicked, this, &ImageSelectionWindow::stage_draft);
    status_row_->addWidget(stage_);
    stage_->hide();
    layout->addLayout(status_row_);
    undo_stage_ = new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Z)), this, [this] {
        --reference_index_;
        apply_reference_version(tr("已撤销暂存"));
    });
    redo_stage_ = new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Y)), this, [this] {
        ++reference_index_;
        apply_reference_version(tr("已重做暂存"));
    });

    actions_ = new QWidget(this);
    auto *toolbar = new QHBoxLayout(actions_);
    toolbar->setContentsMargins(0, 0, 0, 0);
    const auto add_action = [&](const QString &label, auto clicked) {
        auto *button = new QPushButton(label, actions_);
        connect(button, &QPushButton::clicked, this, clicked);
        toolbar->addWidget(button);
    };
    add_action(tr("复制图片"), [this] { QApplication::clipboard()->setImage(preview_->image()); });
    add_action(tr("保存图片"), [this] {
        if (save_desktop_image(*this, preview_->image(), save_suggestion_)) {
            status_->setText(tr("参考图已保存"));
            status_->show();
        }
    });
    add_action(tr("标注"), [this] { annotate(); });
    add_action(tr("贴图"), [this] { pin_desktop_image(preview_->image(), preview_->mapToGlobal(QPoint())); });
    toolbar->addStretch(1);
    add_action(tr("识别"), [this] { emit task_requested(DesktopTask::recognize, preview_->image()); });
    add_action(tr("翻译"), [this] { emit task_requested(DesktopTask::translate_text, preview_->image()); });
    add_action(tr("译图"), [this] { emit task_requested(DesktopTask::translate_image, preview_->image()); });
    actions_->setEnabled(false);
    layout->addWidget(actions_);
    update_reference_actions();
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
    const QFileInfo source(path);
    set_reference(std::move(image), source.fileName(), source.absoluteFilePath());
}

void ImageSelectionWindow::paste_image() {
    if (processing_) {
        return;
    }
    auto image = QApplication::clipboard()->image();
    if (image.isNull()) {
        status_->setText(tr("剪贴板里没有图片。"));
        status_->show();
        return;
    }
    set_reference(std::move(image), tr("剪贴板图片"));
}

void ImageSelectionWindow::set_reference(QImage image, const QString &name, const QString &source_path) {
    filename_->setText(tr("参考图  ·  %1  ·  %2 × %3").arg(name).arg(image.width()).arg(image.height()));
    filename_->setToolTip(source_path);
    if (source_path.isEmpty()) {
        save_suggestion_ = tr("剪贴板图片.png");
    } else {
        const QFileInfo source(source_path);
        save_suggestion_ = source.suffix().compare("png", Qt::CaseInsensitive) == 0 ? source_path
            : source.absoluteDir().filePath(source.completeBaseName() + ".png");
    }
    draft_ = {};
    clear_result();
    reference_versions_.clear();
    reference_versions_.push_back(std::move(image));
    reference_index_ = 0;
    preview_->set_image(reference_versions_.front());
    preview_->reset_view();
    status_->hide();
    actions_->setEnabled(true);
    update_reference_actions();
}

void ImageSelectionWindow::set_processing(bool processing, const QString &message) {
    processing_ = processing;
    choose_->setEnabled(!processing);
    paste_->setEnabled(!processing);
    actions_->setEnabled(!processing && !preview_->image().isNull());
    progress_->setVisible(processing);
    update_reference_actions();
    if (processing) {
        status_->setText(message.isEmpty() ? tr("正在处理") : message);
        status_->show();
    }
}

void ImageSelectionWindow::show_busy() {
    status_->setText(tr("已有任务正在处理，请完成后再试。"));
    status_->show();
}

void ImageSelectionWindow::show_result(const QString &title, const QString &text, const QImage &translated, qsizetype skipped) {
    if (!translated.isNull()) {
        draft_ = translated;
        draft_label_ = tr("译图");
        draft_skipped_ = skipped;
    }
    display_result(translated.isNull() ? title : tr("译图草稿"), text, translated.isNull());
}

void ImageSelectionWindow::annotate() {
    open_annotation_window(preview_->image(), this, [this](QImage marked) {
        draft_ = std::move(marked);
        draft_label_ = tr("标注图");
        draft_skipped_ = 0;
        display_result(tr("标注草稿"), {}, false);
    });
}

void ImageSelectionWindow::stage_draft() {
    if (processing_ || draft_.isNull()) {
        return;
    }
    reference_versions_.resize(reference_index_ + 1);
    reference_versions_.push_back(std::move(draft_));
    draft_ = {};
    ++reference_index_;
    clear_result();
    apply_reference_version(tr("已暂存为参考图"));
}

void ImageSelectionWindow::discard_result() {
    if (processing_ || result_->isHidden()) {
        return;
    }
    draft_ = {};
    draft_label_.clear();
    draft_skipped_ = 0;
    clear_result();
    status_->hide();
    update_reference_actions();
}

void ImageSelectionWindow::apply_reference_version(const QString &message) {
    const auto &image = reference_versions_[reference_index_];
    const bool reset_view = preview_->image().size() != image.size();
    preview_->set_image(image);
    if (reset_view) {
        preview_->reset_view();
    }
    update_reference_actions();
    status_->setText(message);
    status_->show();
}

void ImageSelectionWindow::update_reference_actions() {
    discard_->setText(draft_.isNull() ? tr("关闭结果") : tr("丢弃草稿"));
    discard_->setVisible(!result_->isHidden());
    discard_->setEnabled(!processing_);
    stage_->setVisible(!draft_.isNull());
    stage_->setEnabled(!processing_ && !draft_.isNull());
    undo_stage_->setEnabled(!processing_ && reference_index_ > 0);
    redo_stage_->setEnabled(!processing_ && reference_index_ + 1 < reference_versions_.size());
}

void ImageSelectionWindow::display_result(const QString &title, const QString &text, bool show_text) {
    const bool first_result = result_->isHidden();
    const auto previous_sizes = splitter_->sizes();
    clear_result();
    set_processing(false);
    result_view_ = create_result_view(*this, text, preview_->image(), draft_, draft_.isNull() ? 0 : draft_skipped_,
                                      preview_, draft_label_);
    status_->setText(result_view_.notice.isEmpty() ? title : title + "  ·  " + result_view_.notice);
    status_->show();
    if (result_view_.navigation) {
        header_->addWidget(result_view_.navigation);
        if (show_text && result_view_.text_tab >= 0) {
            result_view_.navigation->setCurrentIndex(result_view_.text_tab);
        }
    }
    status_row_->insertWidget(1, result_view_.actions);
    result_layout_->addWidget(result_view_.content);
    result_->show();
    if (first_result) {
        const int half = splitter_->width() / 2;
        splitter_->setSizes({half, half});
    } else {
        splitter_->setSizes(previous_sizes);
    }
    update_reference_actions();
}

void ImageSelectionWindow::clear_result() {
    delete result_view_.actions;
    delete result_view_.navigation;
    delete result_view_.content;
    result_view_ = {};
    result_->hide();
}
