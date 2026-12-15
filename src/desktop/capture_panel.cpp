#include "capture_panel.h"

#include "desktop_jobs.h"
#include "image_windows.h"

#include <QApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>

#include <utility>

CapturePanel::CapturePanel(QImage image, const QRect &area)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      image_(std::move(image)), area_(area) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("ak_ocr 截图工具栏"));
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(7, 6, 7, 6);
    layout->setSpacing(4);
    auto *size = new QLabel(QStringLiteral("%1 × %2").arg(image_.width()).arg(image_.height()), this);
    size->setStyleSheet("color: #536b85; padding: 0 5px;");
    layout->addWidget(size);
    const auto button = [&](const QString &label, const QString &hint) {
        auto *control = new QPushButton(label, this);
        control->setToolTip(hint);
        layout->addWidget(control);
        return control;
    };
    connect(button(tr("复制"), tr("复制到剪贴板  Ctrl+C")), &QPushButton::clicked, this, &CapturePanel::copy);
    connect(button(tr("标注"), tr("画笔、矩形和箭头")), &QPushButton::clicked, this, &CapturePanel::edit);
    connect(button(tr("贴图"), tr("将截图保持在窗口最上层")), &QPushButton::clicked, this, &CapturePanel::pin);
    recognize_ = button(tr("识别"), tr("识别图片中的文字"));
    translate_ = button(tr("翻译"), tr("翻译识别出的文字"));
    translated_image_ = button(tr("译图"), tr("在截图上回贴译文"));
    connect(recognize_, &QPushButton::clicked, this, [this] { emit task_requested(DesktopTask::recognize); });
    connect(translate_, &QPushButton::clicked, this, [this] { emit task_requested(DesktopTask::translate_text); });
    connect(translated_image_, &QPushButton::clicked, this, [this] { emit task_requested(DesktopTask::translate_image); });
    connect(button(tr("保存"), tr("将截图保存为 PNG")), &QPushButton::clicked, this, &CapturePanel::save);
    connect(button(tr("关闭"), tr("关闭工具栏  Esc")), &QPushButton::clicked, this, &QWidget::close);
    new QShortcut(QKeySequence::Copy, this, [this] { copy(); });
    new QShortcut(QKeySequence::Save, this, [this] { save(); });
    new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
    setStyleSheet("CapturePanel { background: #f8faff; border: 1px solid #cddbf0; }"
                  "QPushButton { color: #173050; background: transparent; border: 1px solid transparent;"
                  "border-radius: 5px; padding: 6px 9px; }"
                  "QPushButton:hover { background: #dceafd; }"
                  "QPushButton:focus { border-color: #3981e5; }"
                  "QPushButton:disabled { color: #7a8593; }");
    adjustSize();
    const auto *screen = QGuiApplication::screenAt(area.center());
    const auto space = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
    const int x = qBound(space.left(), area.right() - width() + 1, qMax(space.left(), space.right() - width() + 1));
    const int y = area.bottom() + height() + 8 <= space.bottom()
        ? area.bottom() + 8 : qMax(space.top(), area.top() - height() - 8);
    move(x, y);
}

void CapturePanel::save() {
    save_desktop_image(*this, image_);
}

void CapturePanel::copy() {
    QApplication::clipboard()->setImage(image_);
    close();
}

void CapturePanel::edit() {
    open_annotation_window(image_);
    close();
}

void CapturePanel::pin() {
    pin_desktop_image(image_, area_.topLeft());
    close();
}

void CapturePanel::set_busy(bool busy) {
    recognize_->setText(busy ? tr("处理中…") : tr("识别"));
    recognize_->setEnabled(!busy);
    translate_->setEnabled(!busy);
    translated_image_->setEnabled(!busy);
}
