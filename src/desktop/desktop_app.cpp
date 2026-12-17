#include "desktop_app.h"

#include "capture_overlay.h"
#include "capture_panel.h"
#include "desktop_settings_dialog.h"
#include "image_windows.h"
#include "result_window.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFileDialog>
#include <QImageReader>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>
#include <QTimer>

namespace {

QIcon tray_icon() {
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#286ed8"));
    painter.drawRoundedRect(QRectF(1, 1, 30, 30), 8, 8);
    painter.setPen(QPen(Qt::white, 2.5));
    painter.drawRoundedRect(QRectF(8, 9, 16, 14), 3, 3);
    painter.drawLine(QPointF(12, 16), QPointF(20, 16));
    return QIcon(pixmap);
}

} // namespace

DesktopApp::DesktopApp() {
    tray_.setIcon(tray_icon());
    capture_action_ = tray_menu_.addAction(tr("截屏"), this, &DesktopApp::capture);
    tray_menu_.addAction(tr("打开图片…"), this, &DesktopApp::choose_image);
    tray_menu_.addAction(tr("打开剪贴板图片"), this, [this] {
        const auto image = QApplication::clipboard()->image();
        if (image.isNull()) {
            tray_.showMessage(tr("剪贴板图片"), tr("剪贴板中没有图片。"));
            return;
        }
        show_actions(image, QRect(QCursor::pos(), QSize(1, 1)));
    });
    tray_menu_.addAction(tr("设置…"), this, &DesktopApp::settings);
    tray_menu_.addSeparator();
    tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("ak_ocr 截屏"));
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            capture();
        }
    });
    connect(&jobs_, &DesktopJobs::completed, this,
            [this](const QString &text, const QString &error, const QImage &image, qsizetype skipped) {
        const bool activate = !overlay_ || !overlay_->isVisible();
        if (!error.isEmpty()) {
            const auto message = error.contains("WinHTTP") && pending_task_ != DesktopTask::recognize
                ? tr("请检查设置中的端口和本机 llama-server。\n\n") + error : error;
            show_result(tr("处理失败"), message, activate);
        } else {
            const auto title = pending_task_ == DesktopTask::recognize ? tr("识别结果") : tr("翻译结果");
            show_result(title, text.isEmpty() ? tr("没有识别到文字。") : text, activate,
                        pending_image_, image, skipped);
        }
        pending_image_ = {};
    });
    qApp->installNativeEventFilter(this);
    tray_.show();
    if (!set_hotkey(DesktopSettings::load().hotkey)) {
        tray_.showMessage(tr("快捷键已被占用"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
    }
}

DesktopApp::~DesktopApp() {
    if (active_hotkey_) {
        UnregisterHotKey(nullptr, active_hotkey_);
    }
    qApp->removeNativeEventFilter(this);
    delete overlay_.data();
    delete actions_.data();
}

bool DesktopApp::nativeEventFilter(const QByteArray &type, void *message, qintptr *) {
    if (type != "windows_dispatcher_MSG" && type != "windows_generic_MSG") {
        return false;
    }
    const auto &event = *static_cast<MSG *>(message);
    if (event.message == WM_HOTKEY && active_hotkey_ && event.wParam == static_cast<WPARAM>(active_hotkey_)) {
        QTimer::singleShot(0, this, &DesktopApp::capture);
        return true;
    }
    return false;
}

bool DesktopApp::set_hotkey(const QKeySequence &sequence) {
    if (active_hotkey_ && sequence == hotkey_) {
        return true;
    }
    if (sequence.count() != 1) {
        return false;
    }
    const auto combination = sequence[0];
    const auto key = combination.key();
    const auto modifiers = combination.keyboardModifiers();
    UINT native_modifiers = MOD_NOREPEAT;
    if (modifiers.testFlag(Qt::ControlModifier)) native_modifiers |= MOD_CONTROL;
    if (modifiers.testFlag(Qt::AltModifier)) native_modifiers |= MOD_ALT;
    if (modifiers.testFlag(Qt::ShiftModifier)) native_modifiers |= MOD_SHIFT;
    if (modifiers.testFlag(Qt::MetaModifier)) native_modifiers |= MOD_WIN;
    UINT native_key = 0;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        native_key = VK_F1 + key - Qt::Key_F1;
    } else if (native_modifiers != MOD_NOREPEAT &&
               ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))) {
        native_key = static_cast<UINT>(key);
    }
    const int next = active_hotkey_ == 1 ? 2 : 1;
    if (!native_key || !RegisterHotKey(nullptr, next, native_modifiers, native_key)) {
        return false;
    }
    if (active_hotkey_) {
        UnregisterHotKey(nullptr, active_hotkey_);
    }
    active_hotkey_ = next;
    hotkey_ = sequence;
    const auto label = tr("截屏  %1").arg(sequence.toString(QKeySequence::NativeText));
    capture_action_->setText(label);
    tray_.setToolTip("ak_ocr  " + label);
    return true;
}

void DesktopApp::capture() {
    if (QApplication::activeModalWidget()) {
        return;
    }
    if (overlay_) {
        overlay_->raise();
        overlay_->activateWindow();
        return;
    }
    const auto previous_panel = actions_ && actions_->isVisible() ? actions_ : QPointer<CapturePanel>{};
    if (previous_panel) {
        previous_panel->hide();
    }
    const auto restore_panel = [this, previous_panel] {
        if (previous_panel && previous_panel == actions_) {
            previous_panel->show();
        }
    };
    QTimer::singleShot(previous_panel ? 60 : 0, this, [this, previous_panel, restore_panel] {
        if (overlay_) {
            return;
        }
        if (QApplication::activeModalWidget()) {
            restore_panel();
            return;
        }
        auto *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen) {
            screen = QGuiApplication::primaryScreen();
        }
        const auto screenshot = screen ? screen->grabWindow(0).toImage() : QImage{};
        if (screenshot.isNull()) {
            tray_.showMessage(tr("无法截取屏幕"), tr("请解锁桌面后重试。"), QSystemTrayIcon::Warning);
            restore_panel();
            return;
        }
        overlay_ = new CaptureOverlay(*screen, screenshot);
        auto *overlay = overlay_.data();
        connect(overlay, &CaptureOverlay::selection_ready, this, [this, previous_panel] {
            if (previous_panel && previous_panel == actions_) {
                actions_.clear();
                previous_panel->close();
            }
        });
        connect(overlay, &CaptureOverlay::task_requested, this, [this, overlay](DesktopTask task, const QImage &image) {
            if (submit_image(image, task)) {
                overlay->close();
            }
        });
        connect(overlay, &QObject::destroyed, this, restore_panel);
        overlay_->show();
        overlay_->raise();
        overlay_->activateWindow();
        overlay_->setFocus();
    });
}

void DesktopApp::show_actions(const QImage &image, const QRect &area) {
    if (QApplication::activeModalWidget()) {
        return;
    }
    if (overlay_) {
        overlay_->close();
    }
    delete actions_.data();
    actions_ = new CapturePanel(image, area);
    auto *panel = actions_.data();
    connect(panel, &CapturePanel::task_requested, this, [this, panel](DesktopTask task) {
        if (submit_image(panel->image(), task)) {
            actions_.clear();
            panel->close();
        }
    });
    actions_->show();
    actions_->activateWindow();
}

bool DesktopApp::submit_image(const QImage &image, DesktopTask task) {
    if (!jobs_.submit(image, task, DesktopSettings::load())) {
        tray_.showMessage(tr("正在处理"), tr("当前任务结束后可以提交新的图片。"));
        return false;
    }
    pending_task_ = task;
    pending_image_ = task == DesktopTask::translate_image ? image : QImage{};
    return true;
}

void DesktopApp::choose_image() {
    const auto path = QFileDialog::getOpenFileName(nullptr, tr("打开图片"), {}, tr("图片 (*.png *.jpg *.jpeg *.bmp *.gif)"));
    if (path.isEmpty()) {
        return;
    }
    open_image(path);
}

void DesktopApp::open_image(const QString &path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(nullptr, tr("打开图片"), reader.errorString());
        return;
    }
    show_actions(image, QRect(QCursor::pos(), QSize(1, 1)));
}

void DesktopApp::settings() {
    if (QApplication::activeModalWidget()) {
        return;
    }
    DesktopSettingsDialog dialog(DesktopSettings::load(), jobs_);
    connect(&dialog, &DesktopSettingsDialog::save_requested, this, [this, &dialog](bool start_service) {
        const auto preferences = dialog.preferences();
        if (!set_hotkey(preferences.hotkey)) {
            QMessageBox::warning(&dialog, tr("截屏快捷键"), tr("快捷键被占用或不受支持。请选择功能键，或带修饰键的字母和数字。"));
            dialog.focus_hotkey();
            return;
        }
        preferences.save();
        set_pinned_image_glow(preferences.pin_image_glow);
        if (start_service) {
            dialog.start_service();
        } else {
            dialog.accept();
        }
    });
    dialog.exec();
}
