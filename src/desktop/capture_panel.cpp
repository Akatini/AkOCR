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
    : QWidget(parent, parent ? Qt::Widget : Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      size_label_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose, parent == nullptr);
    setAttribute(Qt::WA_StyledBackground);
    setCursor(Qt::ArrowCursor);
    setWindowTitle(tr("ak_ocr 截图工具栏"));
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(7, 6, 7, 6);
    layout->setSpacing(4);
    size_label_->setStyleSheet("color: #536b85; padding: 0 5px;");
    layout->addWidget(size_label_);
    const auto button = [&](const QString &label, const QString &hint) {
        auto *control = new QPushButton(label, this);
        control->setToolTip(hint);
        layout->addWidget(control);
        return control;
    };
    connect(button(tr("复制"), tr("复制到剪贴板  Ctrl+C")), &QPushButton::clicked, this, &CapturePanel::copy);
    connect(button(tr("标注"), tr("画笔、矩形和箭头")), &QPushButton::clicked, this, &CapturePanel::annotation_requested);
    connect(button(tr("贴图"), tr("将截图保持在窗口最上层")), &QPushButton::clicked, this, &CapturePanel::pin);
    const auto add_task = [&](DesktopTask task, const QString &label, const QString &hint) {
        const auto index = static_cast<std::size_t>(task);
        auto *control = button(label, hint);
        task_buttons_[index] = control;
        task_hints_[index] = hint;
        connect(control, &QPushButton::clicked, this, [this, task] { emit task_requested(task); });
    };
    add_task(DesktopTask::recognize, tr("识别"), tr("识别图片中的文字"));
    add_task(DesktopTask::translate_text, tr("翻译"), tr("翻译识别出的文字"));
    add_task(DesktopTask::translate_image, tr("译图"), tr("在截图上回贴译文"));
    connect(button(tr("保存"), tr("将截图保存为 PNG")), &QPushButton::clicked, this, &CapturePanel::save);
    connect(button(tr("关闭"), tr("关闭工具栏  Esc")), &QPushButton::clicked, this, &QWidget::close);
    new QShortcut(QKeySequence::Copy, this, [this] { copy(); });
    new QShortcut(QKeySequence::Save, this, [this] { save(); });
    new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
    setStyleSheet("CapturePanel { background: #f8faff; border: 1px solid #cddbf0; }"
                  "QPushButton { color: #173050; background: transparent; border: 1px solid transparent;"
                  "border-radius: 5px; padding: 6px 9px; }"
                  "QPushButton:hover { background: #dceafd; }"
                  "QPushButton:disabled { color: #78879a; background: transparent; }"
                  "QPushButton:focus { border-color: #3981e5; }");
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

void position_capture_toolbar(QWidget &toolbar, const QRect &area) {
    toolbar.adjustSize();
    const auto *parent = toolbar.parentWidget();
    const auto *screen = parent ? parent->screen() : QGuiApplication::screenAt(area.center());
    auto space = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
    if (parent && !toolbar.isWindow()) {
        const QRect parent_area(parent->mapToGlobal(QPoint()), parent->size());
        const auto available = space.intersected(parent_area);
        space = available.isEmpty() ? parent_area : available;
    }
    constexpr int gap = 12;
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
