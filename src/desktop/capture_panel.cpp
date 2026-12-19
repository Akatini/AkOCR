#include "capture_panel.h"

#include "desktop_jobs.h"
#include "image_windows.h"
#include "task_availability.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>

#include <utility>

CapturePanel::CapturePanel(QImage image, const QRect &area, QWidget *parent)
    : DesktopToolbar(parent, parent ? Qt::Widget : Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      size_label_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose, parent == nullptr);
    setWindowTitle(tr("AkOCR 截图工具栏"));
    auto &capture = add_group();
    auto *edit_button = add_button(capture, ToolbarIcon::pen, tr("编辑"), true);
    edit_button->setToolTip(tr("编辑选区"));
    connect(edit_button, &QPushButton::clicked, this, &CapturePanel::annotation_requested);
    auto *copy_button = add_button(capture, ToolbarIcon::copy, tr("复制"), true);
    copy_button->setToolTip(tr("复制到剪贴板  Ctrl+C"));
    connect(copy_button, &QPushButton::clicked, this, &CapturePanel::copy);
    auto *pin_button = add_button(capture, ToolbarIcon::pin, tr("贴图"), true);
    pin_button->setToolTip(tr("将截图保持在窗口最上层"));
    connect(pin_button, &QPushButton::clicked, this, &CapturePanel::pin);

    auto &ocr = add_group();
    const auto add_task = [&](DesktopTask task, ToolbarIcon icon, const QString &label, const QString &hint) {
        const auto index = static_cast<std::size_t>(task);
        auto *control = add_button(ocr, icon, label, true);
        task_buttons_[index] = control;
        task_hints_[index] = hint;
        connect(control, &QPushButton::clicked, this, [this, task] { emit task_requested(task); });
    };
    add_task(DesktopTask::recognize, ToolbarIcon::recognize, tr("识别"), tr("识别图片中的文字"));
    add_task(DesktopTask::translate_text, ToolbarIcon::translate, tr("翻译"), tr("翻译识别出的文字"));
    add_task(DesktopTask::translate_image, ToolbarIcon::image, tr("译图"), tr("在截图上回贴译文"));

    auto &file = add_group();
    auto *save_button = add_button(file, ToolbarIcon::save, tr("保存"));
    save_button->setToolTip(tr("保存为 PNG  Ctrl+S"));
    connect(save_button, &QPushButton::clicked, this, &CapturePanel::save);
    auto *close_button = add_button(file, ToolbarIcon::close, tr("关闭"));
    close_button->setToolTip(tr("关闭工具栏  Esc"));
    connect(close_button, &QPushButton::clicked, this, &QWidget::close);
    size_label_->setFont(QFont(QStringLiteral("Consolas")));
    add_group().addWidget(size_label_);
    new QShortcut(QKeySequence::Copy, this, [this] { copy(); });
    new QShortcut(QKeySequence::Save, this, [this] { save(); });
    new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
    set_capture(std::move(image), area);
}

void CapturePanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    update_task_availability(check_task_availability(DesktopSettings::load()));
}

void CapturePanel::update_task_availability(const TaskAvailability &availability) {
    for (std::size_t i = 0; i < task_buttons_.size(); ++i) {
        const auto reason = availability.reason(static_cast<DesktopTask>(i));
        task_buttons_[i]->setEnabled(reason.isEmpty());
        task_buttons_[i]->setToolTip(reason.isEmpty() ? task_hints_[i] : reason);
    }
}

void CapturePanel::set_capture(QImage image, const QRect &area) {
    image_ = std::move(image);
    area_ = area;
    size_label_->setText(QStringLiteral("%1 × %2").arg(image_.width()).arg(image_.height()));
    position_capture_toolbar(*this, area_);
}

void position_capture_toolbar(DesktopToolbar &toolbar, const QRect &area) {
    const auto *parent = toolbar.parentWidget();
    const auto *screen = parent ? parent->screen() : QGuiApplication::screenAt(area.center());
    auto space = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
    if (parent && !toolbar.isWindow()) {
        const QRect parent_area(parent->mapToGlobal(QPoint()), parent->size());
        const auto available = space.intersected(parent_area);
        space = available.isEmpty() ? parent_area : available;
    }
    toolbar.fit_width(space.width());
    toolbar.adjustSize();
    constexpr int gap = 8;
    const int lowest_y = qMax(space.top(), space.bottom() - toolbar.height() + 1);
    const int below = area.bottom() + 1 + gap;
    const int above = area.top() - toolbar.height() - gap;
    int y = below;
    if (below > lowest_y) {
        if (above >= space.top()) {
            y = above;
        } else {
            y = qMin(lowest_y, area.bottom() + 1 - toolbar.height() - gap);
        }
    }
    const int x = qBound(space.left(), area.right() + 1 - toolbar.width(),
                         qMax(space.left(), space.right() - toolbar.width() + 1));
    const QPoint position(x, qBound(space.top(), y, lowest_y));
    toolbar.move(parent && !toolbar.isWindow() ? parent->mapFromGlobal(position) : position);
}

void CapturePanel::closeEvent(QCloseEvent *event) {
    QWidget::closeEvent(event);
    emit dismissed();
}

void CapturePanel::save() {
    const QPointer<CapturePanel> panel(this);
    auto *window_to_hide = window();
    window_to_hide->hide();
    emit saving_changed(true);
    const auto saved = save_desktop_image(*this, image_);
    if (!panel) {
        return;
    }
    if (saved) {
        close();
    } else {
        window_to_hide->show();
        window_to_hide->activateWindow();
        emit saving_changed(false);
    }
}

void CapturePanel::copy() {
    QApplication::clipboard()->setImage(image_);
    close();
}

void CapturePanel::pin() {
    pin_desktop_image(image_, area_.topLeft());
    close();
}
