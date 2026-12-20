#include "image_selection_window.h"

#include "desktop_jobs.h"
#include "desktop_theme.h"
#include "desktop_toolbar.h"
#include "image_windows.h"
#include "progress_spinner.h"
#include "window_pin_button.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStringList>
#include <QTabBar>
#include <QVBoxLayout>

#include <utility>

namespace {

constexpr std::size_t task_index(DesktopTask task) {
    return static_cast<std::size_t>(task);
}

struct WorkbenchColors {
    const char *shell;
    const char *bar;
    const char *border;
    const char *canvas;
    const char *text;
    const char *muted;
    const char *hover;
    const char *selected;
    const char *accent;
    const char *primary;
    const char *primary_text;
    const char *disabled;
    const char *focus;
};

WorkbenchColors workbench_colors(const QWidget &widget) {
    if (DesktopTheme::instance().uses_dark_colors(widget)) {
        return {"#1b2232", "#222b3e", "#3d4961", "#242e43", "#e7ebf6", "#aebbd3",
                "#2e3951", "#343f6c", "#c4cdff", "#abb7ff", "#1d285d", "#858fac", "#91a1ff"};
    }
    return {"#fcfcff", "#f7f8fc", "#d9e1ee", "#eaf0f8", "#26334e", "#566582",
            "#eef2fb", "#e8ecff", "#4254b2", "#4d5fc3", "#ffffff", "#7b849a", "#6576e5"};
}

} // namespace

ImageSelectionWindow::ImageSelectionWindow() : QWidget(nullptr, Qt::Window) {
    setWindowTitle(tr("AkOCR 图片工作台"));
    setObjectName("imageWorkbench");
    resize(940, 560);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    const auto action = [this](QHBoxLayout &row, ToolbarIcon icon, const QString &title, const QString &label = {}) {
        auto *button = new QPushButton(label);
        button->setAccessibleName(title);
        button->setToolTip(title);
        button->setIconSize(QSize(16, 16));
        action_icons_.emplaceBack(button, icon);
        row.addWidget(button);
        return button;
    };
    auto *header = new QWidget(this);
    header->setObjectName("workbenchHeader");
    auto *header_row = new QHBoxLayout(header);
    header_row->setContentsMargins(12, 10, 12, 10);
    header_row->setSpacing(6);
    choose_ = action(*header_row, ToolbarIcon::folder, tr("选择图片…"), tr("选择图片…"));
    choose_->setProperty("workbenchOutlined", true);
    choose_->setShortcut(QKeySequence::Open);
    connect(choose_, &QPushButton::clicked, this, &ImageSelectionWindow::choose_file);
    paste_ = action(*header_row, ToolbarIcon::clipboard, tr("粘贴图片"), tr("粘贴"));
    paste_->setShortcut(QKeySequence::Paste);
    paste_->setToolTip(tr("粘贴剪贴板中的图片（%1）").arg(paste_->shortcut().toString(QKeySequence::NativeText)));
    connect(paste_, &QPushButton::clicked, this, &ImageSelectionWindow::paste_image);

    filename_ = new QLabel(header);
    filename_->setObjectName("workbenchFilename");
    filename_->setTextFormat(Qt::PlainText);
    filename_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    header_row->addWidget(filename_, 1);

    auto *tabs = new QWidget(header);
    tabs->setObjectName("workbenchTabs");
    auto *tab_row = new QHBoxLayout(tabs);
    tab_row->setContentsMargins(3, 3, 3, 3);
    tab_row->setSpacing(1);
    const auto add_task = [&](DesktopTask task, const QString &label) {
        auto *button = new QPushButton(label, tabs);
        button->setCheckable(true);
        task_buttons_[task_index(task)] = button;
        tab_row->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, task] { select_task(task); });
    };
    add_task(DesktopTask::recognize, tr("识别"));
    add_task(DesktopTask::translate_text, tr("译文"));
    add_task(DesktopTask::translate_image, tr("译图"));
    annotation_button_ = new QPushButton(tr("编辑结果"), tabs);
    annotation_button_->setCheckable(true);
    tab_row->addWidget(annotation_button_);
    connect(annotation_button_, &QPushButton::clicked, this, [this] {
        showing_annotation_ = true;
        display_result();
    });
    header_row->addWidget(tabs);
    new WindowPinButton(*this);
    layout->addWidget(header);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    splitter_->setObjectName("workbenchSplitter");
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(10);
    const auto pane_layout = [](QWidget &pane) {
        auto *column = new QVBoxLayout(&pane);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(4);
        return column;
    };
    const auto pane_title = [](QWidget &pane, const QString &text) {
        auto *label = new QLabel(text, &pane);
        label->setFixedHeight(21);
        label->setTextFormat(Qt::PlainText);
        label->setProperty("workbenchPaneTitle", true);
        return label;
    };
    auto *reference = new QWidget;
    auto *reference_layout = pane_layout(*reference);
    reference_layout->addWidget(pane_title(*reference, tr("参考图")));
    preview_ = new ImagePreview({}, reference);
    preview_->setContentsMargins(8, 8, 8, 8);
    reference_layout->addWidget(preview_, 1);

    result_ = new QWidget;
    auto *result_pane = pane_layout(*result_);
    result_title_ = pane_title(*result_, {});
    result_title_->setObjectName("workbenchResultTitle");
    result_title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    result_pane->addWidget(result_title_);
    auto *result_canvas = new QWidget(result_);
    result_canvas->setObjectName("workbenchResultCanvas");
    result_layout_ = new QVBoxLayout(result_canvas);
    result_layout_->setContentsMargins(0, 0, 0, 0);
    result_layout_->setSpacing(0);
    result_pane->addWidget(result_canvas, 1);

    progress_ = new QWidget(result_canvas);
    progress_->setObjectName("imageSelectionProgress");
    auto *progress_layout = new QVBoxLayout(progress_);
    progress_label_ = new QLabel(progress_);
    progress_layout->addStretch();
    progress_layout->addWidget(new ProgressSpinner(progress_), 0, Qt::AlignHCenter);
    progress_layout->addWidget(progress_label_, 0, Qt::AlignHCenter);
    progress_layout->addStretch();
    result_layout_->addWidget(progress_, 1);
    progress_->hide();

    const auto footer = [](QWidget &pane, QVBoxLayout &column) {
        auto *widget = new QWidget(&pane);
        widget->setProperty("workbenchFooter", true);
        widget->setFixedHeight(36);
        auto *row = new QHBoxLayout(widget);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(3);
        column.addWidget(widget);
        return row;
    };
    actions_ = new QWidget(reference);
    auto *reference_actions = new QHBoxLayout(actions_);
    reference_actions->setContentsMargins(0, 0, 0, 0);
    reference_actions->setSpacing(2);
    auto *reference_footer = footer(*reference, *reference_layout);
    reference_footer->addWidget(actions_);
    reference_footer->addStretch();
    auto *copy = action(*reference_actions, ToolbarIcon::copy, tr("复制图片"), tr("复制"));
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setImage(preview_->image()); });
    auto *save = action(*reference_actions, ToolbarIcon::save, tr("保存图片"), tr("保存"));
    connect(save, &QPushButton::clicked, this, [this] {
        if (save_desktop_image(*this, preview_->image(), save_suggestion_)) {
            status_->setText(tr("参考图已保存"));
        }
    });
    auto *edit = action(*reference_actions, ToolbarIcon::pen, tr("编辑"), tr("编辑"));
    connect(edit, &QPushButton::clicked, this, &ImageSelectionWindow::annotate);
    auto *pin = action(*reference_actions, ToolbarIcon::pin, tr("贴图"), tr("贴图"));
    connect(pin, &QPushButton::clicked, this, [this] { pin_desktop_image(preview_->image(), preview_->mapToGlobal(QPoint())); });

    undo_button_ = action(*reference_footer, ToolbarIcon::undo, tr("撤销暂存"));
    redo_button_ = action(*reference_footer, ToolbarIcon::redo, tr("重做暂存"));
    undo_button_->setToolTip(tr("撤销暂存（Ctrl+Z）"));
    redo_button_->setToolTip(tr("重做暂存（Ctrl+Y）"));
    connect(undo_button_, &QPushButton::clicked, this, &ImageSelectionWindow::undo_reference);
    connect(redo_button_, &QPushButton::clicked, this, &ImageSelectionWindow::redo_reference);
    undo_stage_ = new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Z)), this,
                               [this] { undo_reference(); });
    redo_stage_ = new QShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, Qt::Key_Y)), this,
                               [this] { redo_reference(); });

    result_actions_ = footer(*result_, *result_pane);
    result_actions_->addStretch();
    discard_ = new QPushButton;
    result_actions_->addWidget(discard_);
    connect(discard_, &QPushButton::clicked, this, &ImageSelectionWindow::discard_result);
    stage_ = action(*result_actions_, ToolbarIcon::done, tr("暂存到左侧"), tr("暂存到左侧"));
    stage_->setProperty("workbenchPrimary", true);
    stage_->setToolTip(tr("将右图应用为参考图。Ctrl+Z 撤销，Ctrl+Y 重做。"));
    connect(stage_, &QPushButton::clicked, this, &ImageSelectionWindow::stage_draft);

    splitter_->addWidget(reference);
    splitter_->addWidget(result_);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 1);
    result_->hide();
    auto *workspace = new QVBoxLayout;
    workspace->setContentsMargins(12, 8, 12, 0);
    workspace->addWidget(splitter_);
    layout->addLayout(workspace, 1);

    auto *status_bar = new QWidget(this);
    status_bar->setObjectName("workbenchStatusBar");
    auto *status_row = new QHBoxLayout(status_bar);
    status_row->setContentsMargins(12, 3, 12, 3);
    status_ = new QLabel(status_bar);
    status_->setObjectName("imageSelectionStatus");
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status_row->addWidget(status_, 1);
    auto *zoom_reset = new QPushButton(tr("重置缩放"), status_bar);
    zoom_reset->setAccessibleName(tr("重置缩放"));
    zoom_reset->setToolTip(tr("恢复预览缩放和位置"));
    auto size_policy = zoom_reset->sizePolicy();
    size_policy.setRetainSizeWhenHidden(true);
    zoom_reset->setSizePolicy(size_policy);
    zoom_reset->hide();
    status_row->addWidget(zoom_reset);
    connect(zoom_reset, &QPushButton::clicked, preview_, &ImagePreview::reset_view);
    connect(preview_, &ImagePreview::zoom_changed, zoom_reset, [zoom_reset](double zoom) {
        const bool zoomed = !qFuzzyCompare(zoom, 1.0);
        if (zoomed) {
            zoom_reset->setText(tr("%1% · 重置").arg(qRound(zoom * 100)));
        }
        zoom_reset->setVisible(zoomed);
    });
    layout->addWidget(status_bar);

    filename_->installEventFilter(this);
    apply_appearance();
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, &ImageSelectionWindow::apply_appearance);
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
        return;
    }
    set_reference(std::move(image), tr("剪贴板图片"));
}

void ImageSelectionWindow::set_reference(QImage image, const QString &name, const QString &source_path) {
    file_name_ = name;
    filename_->setToolTip(source_path.isEmpty() ? name : source_path);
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
    update_file_label();
    status_->setText(tr("滚轮缩放 · 拖动平移"));
    update_task_availability(check_task_availability(DesktopSettings::load()));
}

void ImageSelectionWindow::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_task_availability(check_task_availability(DesktopSettings::load()));
}

bool ImageSelectionWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == filename_ && event->type() == QEvent::Resize) {
        update_file_label();
    }
    return QWidget::eventFilter(watched, event);
}

void ImageSelectionWindow::update_file_label() {
    const auto size = preview_->image().size();
    const auto text = file_name_.isEmpty() ? QString() : tr("%1  ·  %2 × %3").arg(file_name_).arg(size.width()).arg(size.height());
    filename_->setText(filename_->fontMetrics().elidedText(text, Qt::ElideMiddle, filename_->width()));
    filename_->setAccessibleName(text);
}

void ImageSelectionWindow::apply_appearance() {
    const auto colors = workbench_colors(*this);
    setStyleSheet(QStringLiteral(
        "#imageWorkbench { background: %1; }"
        "#workbenchHeader, #workbenchStatusBar { background: %2; }"
        "#workbenchHeader { border-bottom: 1px solid %3; }"
        "#workbenchStatusBar { border-top: 1px solid %3; }"
        "QLabel[workbenchPaneTitle=true] { color: %5; font-weight: 600; padding: 0 2px; }"
        "#workbenchResultTitle { color: %9; }"
        "#workbenchFilename, #imageSelectionStatus { color: %6; }"
        "#workbenchTabs { background: %1; border: 1px solid %3; border-radius: 8px; }"
        "#workbenchTabs QPushButton { color: %6; }"
        "#workbenchHeader QPushButton, #workbenchStatusBar QPushButton, QWidget[workbenchFooter=true] QPushButton {"
        " color: %5; background: transparent; border: 1px solid transparent;"
        " border-radius: 5px; padding: 0 7px; min-height: 26px; }"
        "#workbenchHeader QPushButton:hover, #workbenchStatusBar QPushButton:hover,"
        " QWidget[workbenchFooter=true] QPushButton:hover { background: %7; }"
        "#workbenchHeader QPushButton[workbenchOutlined=true] { border-color: %3; }"
        "#workbenchTabs QPushButton:checked { background: %8; color: %9; font-weight: 600; }"
        "QWidget[workbenchFooter=true] QPushButton[workbenchPrimary=true] { background: %10; color: %11; font-weight: 600; }"
        "#workbenchHeader QPushButton:focus, #workbenchStatusBar QPushButton:focus,"
        " QWidget[workbenchFooter=true] QPushButton:focus, QWidget[workbenchFooter=true] QPushButton[workbenchPrimary=true]:hover"
        " { border-color: %13; }"
        "#workbenchHeader QPushButton:disabled, #workbenchStatusBar QPushButton:disabled, #workbenchTabs QPushButton:disabled,"
        " QWidget[workbenchFooter=true] QPushButton:disabled { color: %12; background: transparent; }"
        "#imageSelectionProgress { background: %4; border: 1px solid %3; border-radius: 7px; }"
        "#imageSelectionProgress QLabel { color: %5; }"
        "#workbenchResultCanvas QPlainTextEdit { color: %5; background: %1; border: 1px solid %3;"
        " border-radius: 7px; padding: 9px; selection-background-color: %8; selection-color: %5; }"
        "#workbenchSplitter::handle:horizontal { background: %3; border-left: 4px solid %1; border-right: 4px solid %1; }"
    ).arg(colors.shell, colors.bar, colors.border, colors.canvas, colors.text, colors.muted, colors.hover,
          colors.selected, colors.accent, colors.primary, colors.primary_text, colors.disabled, colors.focus));

    for (const auto &[button, icon] : action_icons_) {
        const QColor normal(button == stage_ ? colors.primary_text : colors.text);
        button->setIcon(desktop_toolbar_icon(icon, normal, QColor(colors.disabled)));
    }
    preview_->set_canvas_colors(QColor(colors.canvas), QColor(colors.border), QColor(colors.muted));
    apply_result_appearance();
}

void ImageSelectionWindow::apply_result_appearance() {
    const auto colors = workbench_colors(*this);
    if (auto *image = qobject_cast<ImagePreview *>(result_view_.content)) {
        image->setContentsMargins(preview_->contentsMargins());
        image->set_canvas_colors(QColor(colors.canvas), QColor(colors.border), QColor(colors.muted));
    }
    if (auto *copy = result_view_.copy_button) {
        copy->setIconSize(QSize(16, 16));
        copy->setIcon(desktop_toolbar_icon(ToolbarIcon::copy, QColor(colors.text), QColor(colors.disabled)));
    }
    if (auto *pin = result_view_.pin_button) {
        pin->setIconSize(QSize(16, 16));
        pin->setIcon(desktop_toolbar_icon(ToolbarIcon::pin, QColor(colors.text), QColor(colors.disabled)));
    }
}

void ImageSelectionWindow::update_task_availability(const TaskAvailability &availability) {
    availability_ = availability;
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
    if (!showing_annotation_ && selected_task_ && !running_task_ && !task_results_[task_index(*selected_task_)] &&
        availability_.reason(*selected_task_).isEmpty()) {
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
    update_file_label();
    update_reference_actions();
    status_->setText(message);
}

void ImageSelectionWindow::undo_reference() {
    if (!running_task_ && reference_index_ > 0) {
        --reference_index_;
        apply_reference_version(tr("已撤销暂存"));
    }
}

void ImageSelectionWindow::redo_reference() {
    if (!running_task_ && reference_index_ + 1 < reference_versions_.size()) {
        ++reference_index_;
        apply_reference_version(tr("已重做暂存"));
    }
}

void ImageSelectionWindow::update_reference_actions() {
    const bool processing = running_task_.has_value();
    const bool has_reference = !preview_->image().isNull();
    choose_->setEnabled(!processing);
    paste_->setEnabled(!processing);
    actions_->setEnabled(!processing && has_reference);
    for (std::size_t i = 0; i < task_buttons_.size(); ++i) {
        const auto reason = has_reference ? availability_.reason(static_cast<DesktopTask>(i)) : tr("请先选择或粘贴图片。");
        task_buttons_[i]->setEnabled(reason.isEmpty());
        task_buttons_[i]->setToolTip(reason);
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
    const bool can_undo = !processing && reference_index_ > 0;
    const bool can_redo = !processing && reference_index_ + 1 < reference_versions_.size();
    undo_stage_->setEnabled(can_undo);
    redo_stage_->setEnabled(can_redo);
    undo_button_->setEnabled(can_undo);
    redo_button_->setEnabled(can_redo);
}

void ImageSelectionWindow::display_result() {
    const bool first_result = result_->isHidden();
    const auto previous_sizes = splitter_->sizes();
    clear_result();
    result_title_->clear();
    status_->setText(preview_->image().isNull() ? QString() : tr("滚轮缩放 · 拖动平移"));
    if (showing_annotation_) {
        result_view_ = create_result_view(*result_, {}, preview_->image(), annotation_, 0, preview_);
        result_title_->setText(tr("编辑草稿"));
    } else if (selected_task_) {
        const auto &result = task_results_[task_index(*selected_task_)];
        if (result) {
            const auto text = result->image.isNull() ? result->text : QString{};
            result_view_ = create_result_view(*result_, text, preview_->image(), result->image, result->skipped, preview_);
            result_title_->setText(result->image.isNull() ? result->title : tr("译图草稿"));
            if (result->image.isNull()) {
                status_->setText(tr("滚轮滚动 · Ctrl+滚轮缩放文字"));
            }
        } else if (running_task_) {
            result_title_->setText(task_buttons_[task_index(*selected_task_)]->text());
            progress_label_->setText(*running_task_ == *selected_task_ ? task_progress_title(*selected_task_)
                                                                      : tr("等待当前任务完成…"));
            progress_->show();
        }
    }
    if (result_view_.content) {
        if (result_view_.pin_button) {
            result_view_.copy_button->setAccessibleName(tr("复制图片"));
            result_view_.copy_button->setText(tr("复制"));
            result_view_.copy_button->setToolTip(tr("复制右侧图片"));
        }
        if (!result_view_.notice.isEmpty()) {
            status_->setText(result_view_.notice);
        }
        apply_result_appearance();
        result_actions_->insertWidget(0, result_view_.actions);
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
