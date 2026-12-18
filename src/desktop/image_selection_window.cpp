#include "image_selection_window.h"

#include "desktop_jobs.h"
#include "image_windows.h"

#include <QApplication>
#include <QBasicTimer>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStringList>
#include <QStyle>
#include <QTabBar>
#include <QVBoxLayout>

#include <utility>

namespace {

constexpr std::size_t task_index(DesktopTask task) {
    return static_cast<std::size_t>(task);
}

class ProgressSpinner final : public QWidget {
public:
    explicit ProgressSpinner(QWidget *parent) : QWidget(parent) { setFixedSize(30, 30); }

private:
    void showEvent(QShowEvent *) override { timer_.start(35, this); }
    void hideEvent(QHideEvent *) override { timer_.stop(); }
    void timerEvent(QTimerEvent *) override {
        angle_ = (angle_ - 16 * 16) % (360 * 16);
        update();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF track = QRectF(rect()).adjusted(3, 3, -3, -3);
        painter.setPen(QPen(palette().color(QPalette::Mid), 2));
        painter.drawEllipse(track);
        painter.setPen(QPen(palette().color(QPalette::Highlight), 3, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(track, angle_, 104 * 16);
    }

    QBasicTimer timer_;
    int angle_ = 0;
};

} // namespace

ImageSelectionWindow::ImageSelectionWindow() : QWidget(nullptr, Qt::Window) {
    setWindowTitle(tr("ak_ocr 图片工作台"));
    resize(880, 560);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);

    auto *header = new QHBoxLayout;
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
    header->addWidget(choose_);
    header->addWidget(paste_);
    header->addWidget(filename_, 1);
    const auto add_task = [&](DesktopTask task, const QString &label) {
        auto *button = new QPushButton(label, this);
        button->setCheckable(true);
        task_buttons_[task_index(task)] = button;
        header->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, task] { select_task(task); });
    };
    add_task(DesktopTask::recognize, tr("识别"));
    add_task(DesktopTask::translate_text, tr("译文"));
    add_task(DesktopTask::translate_image, tr("译图"));
    annotation_button_ = new QPushButton(tr("标注图"), this);
    annotation_button_->setCheckable(true);
    header->addWidget(annotation_button_);
    connect(annotation_button_, &QPushButton::clicked, this, [this] {
        showing_annotation_ = true;
        display_result();
    });
    layout->addLayout(header);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setChildrenCollapsible(false);
    preview_ = new ImagePreview;
    result_ = new QWidget;
    result_layout_ = new QVBoxLayout(result_);
    result_layout_->setContentsMargins(0, 0, 0, 0);
    progress_ = new QWidget(result_);
    progress_->setObjectName("imageSelectionProgress");
    auto *progress_layout = new QVBoxLayout(progress_);
    progress_label_ = new QLabel(progress_);
    progress_layout->addStretch();
    progress_layout->addWidget(new ProgressSpinner(progress_), 0, Qt::AlignHCenter);
    progress_layout->addWidget(progress_label_, 0, Qt::AlignHCenter);
    progress_layout->addStretch();
    result_layout_->addWidget(progress_, 1);
    progress_->hide();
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
    if (running_task_) {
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
    if (running_task_) {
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
    reset_results();
    reference_versions_.clear();
    reference_versions_.push_back(std::move(image));
    reference_index_ = 0;
    preview_->set_image(reference_versions_.front());
    preview_->reset_view();
    status_->hide();
    actions_->setEnabled(true);
    update_reference_actions();
}

void ImageSelectionWindow::select_task(DesktopTask task) {
    selected_task_ = task;
    showing_annotation_ = false;
    auto &result = task_results_[task_index(task)];
    if (result && result->failed) {
        result.reset();
    }
    request_selected_task();
    display_result();
}

void ImageSelectionWindow::request_selected_task() {
    if (!showing_annotation_ && selected_task_ && !running_task_ && !task_results_[task_index(*selected_task_)]) {
        emit task_requested(*selected_task_, preview_->image());
    }
}

void ImageSelectionWindow::begin_task(DesktopTask task) {
    running_task_ = task;
    display_result();
}

void ImageSelectionWindow::show_busy() {
    if (selected_task_) {
        task_results_[task_index(*selected_task_)] = TaskResult{
            tr("已有任务正在处理"), tr("当前任务结束后，可再次点击右上角重试。"), {}, 0, true
        };
    }
}

void ImageSelectionWindow::show_result(DesktopTask task, const QString &title, const QString &text,
                                       const QImage &translated, qsizetype skipped, bool failed) {
    running_task_.reset();
    auto &result = task_results_[task_index(task)];
    if (task == DesktopTask::translate_image && translated.isNull() && !failed) {
        result = TaskResult{tr("译图失败"), image_translation_failure_message(!text.isEmpty(), skipped), {}, 0, true};
    } else {
        result = TaskResult{title, text, translated, skipped, failed};
        if (task == DesktopTask::translate_image && !failed && !text.isEmpty()) {
            task_results_[task_index(DesktopTask::translate_text)] = TaskResult{tr("翻译结果"), text, {}, 0, false};
        }
    }
    request_selected_task();
    display_result();
}

void ImageSelectionWindow::annotate() {
    open_annotation_window(preview_->image(), this, [this](QImage marked) {
        annotation_ = std::move(marked);
        showing_annotation_ = true;
        display_result();
    });
}

const QImage &ImageSelectionWindow::visible_draft() const {
    static const QImage empty;
    if (showing_annotation_) {
        return annotation_;
    }
    if (selected_task_) {
        const auto &result = task_results_[task_index(*selected_task_)];
        if (result) {
            return result->image;
        }
    }
    return empty;
}

void ImageSelectionWindow::stage_draft() {
    if (running_task_ || visible_draft().isNull()) {
        return;
    }
    reference_versions_.resize(reference_index_ + 1);
    reference_versions_.push_back(visible_draft());
    ++reference_index_;
    apply_reference_version(tr("已暂存为参考图"));
}

void ImageSelectionWindow::discard_result() {
    if (result_->isHidden()) {
        return;
    }
    if (showing_annotation_) {
        annotation_ = {};
    } else if (selected_task_) {
        task_results_[task_index(*selected_task_)].reset();
    }
    selected_task_.reset();
    showing_annotation_ = false;
    display_result();
}

void ImageSelectionWindow::apply_reference_version(const QString &message) {
    reset_results();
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
    const bool processing = running_task_.has_value();
    const bool has_reference = !preview_->image().isNull();
    choose_->setEnabled(!processing);
    paste_->setEnabled(!processing);
    actions_->setEnabled(!processing && has_reference);
    for (std::size_t i = 0; i < task_buttons_.size(); ++i) {
        task_buttons_[i]->setEnabled(has_reference);
        task_buttons_[i]->setChecked(!showing_annotation_ && selected_task_ && task_index(*selected_task_) == i);
    }
    annotation_button_->setVisible(!annotation_.isNull());
    annotation_button_->setChecked(showing_annotation_);
    const bool has_draft = !visible_draft().isNull();
    discard_->setText(has_draft ? tr("丢弃草稿") : tr("关闭结果"));
    discard_->setVisible(!result_->isHidden());
    discard_->setEnabled(!progress_->isVisible());
    stage_->setVisible(has_draft);
    stage_->setEnabled(!processing && has_draft);
    undo_stage_->setEnabled(!processing && reference_index_ > 0);
    redo_stage_->setEnabled(!processing && reference_index_ + 1 < reference_versions_.size());
}

void ImageSelectionWindow::display_result() {
    const bool first_result = result_->isHidden();
    const auto previous_sizes = splitter_->sizes();
    clear_result();
    status_->hide();
    if (showing_annotation_) {
        result_view_ = create_result_view(*this, {}, preview_->image(), annotation_, 0, preview_);
        status_->setText(tr("标注草稿"));
    } else if (selected_task_) {
        const auto &result = task_results_[task_index(*selected_task_)];
        if (result) {
            const auto text = result->image.isNull() ? result->text : QString{};
            result_view_ = create_result_view(*this, text, preview_->image(), result->image, result->skipped, preview_);
            status_->setText(result->image.isNull() ? result->title : tr("译图草稿"));
        } else if (running_task_) {
            progress_label_->setText(*running_task_ == *selected_task_ ? task_progress_title(*selected_task_)
                                                                      : tr("等待当前任务完成…"));
            progress_->show();
        }
    }
    if (result_view_.content) {
        if (!result_view_.notice.isEmpty()) {
            status_->setText(status_->text() + "  ·  " + result_view_.notice);
        }
        status_->show();
        status_row_->insertWidget(1, result_view_.actions);
        result_layout_->addWidget(result_view_.content, 1);
    }
    const bool show_panel = result_view_.content || !progress_->isHidden();
    result_->setVisible(show_panel);
    if (show_panel && first_result) {
        const int half = splitter_->width() / 2;
        splitter_->setSizes({half, half});
    } else if (show_panel) {
        splitter_->setSizes(previous_sizes);
    }
    update_reference_actions();
}

void ImageSelectionWindow::clear_result() {
    progress_->hide();
    delete result_view_.actions;
    delete result_view_.navigation;
    delete result_view_.content;
    result_view_ = {};
}

void ImageSelectionWindow::reset_results() {
    task_results_ = {};
    selected_task_.reset();
    annotation_ = {};
    showing_annotation_ = false;
    display_result();
}
