#include "desktop_app.h"

#include "capture_overlay.h"
#include "capture_panel.h"
#include "desktop_magnifier.h"
#include "desktop_settings_dialog.h"
#include "desktop_theme.h"
#include "desktop_toolbar.h"
#include "image_selection_window.h"
#include "image_windows.h"
#include "result_window.h"
#include "startup_settings.h"
#include "task_availability.h"

#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#include <QApplication>
#include <QCursor>
#include <QDialog>
#include <QMessageBox>
#include <QScreen>
#include <QTimer>
#include <QWindow>

#include <string_view>
#include <utility>

namespace {

BOOL CALLBACK collect_capture_window(HWND window, LPARAM context) {
    if (!IsWindowVisible(window) || IsIconic(window) || window == GetShellWindow()) {
        return TRUE;
    }
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_EX_TRANSPARENT) ||
        ((style & WS_EX_TOOLWINDOW) && (style & WS_EX_NOACTIVATE))) {
        return TRUE;
    }
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    const std::wstring_view window_class(name);
    if (window_class == L"Progman" || window_class == L"WorkerW" ||
        window_class == L"Shell_TrayWnd" || window_class == L"Shell_SecondaryTrayWnd") {
        return TRUE;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) {
        return TRUE;
    }
    RECT frame{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) &&
        !GetWindowRect(window, &frame)) {
        return TRUE;
    }
    if (frame.right > frame.left && frame.bottom > frame.top) {
        auto &frames = *reinterpret_cast<QList<QRect> *>(context);
        frames.append(QRect(frame.left, frame.top, frame.right - frame.left, frame.bottom - frame.top));
    }
    return TRUE;
}

// Raw Input reports both sides of Ctrl and Alt under the same virtual key.
unsigned int chord_virtual_key(const RAWKEYBOARD &key) {
    const bool extended = key.Flags & RI_KEY_E0;
    switch (key.VKey) {
    case VK_CONTROL: return extended ? VK_RCONTROL : VK_LCONTROL;
    case VK_MENU: return extended ? VK_RMENU : VK_LMENU;
    case VK_SHIFT: return MapVirtualKeyW(key.MakeCode, MAPVK_VSC_TO_VK_EX);
    default: return key.VKey;
    }
}

bool magnifier_conflicts(const DesktopSettings &settings) {
    return settings.magnifier_enabled && settings.hotkey.is_valid() && settings.magnifier_hotkey.is_valid() &&
        settings.hotkey.to_string() == settings.magnifier_hotkey.to_string();
}

} // namespace

DesktopApp::DesktopApp() {
    const auto preferences = DesktopSettings::load();
    DesktopTheme::instance().apply(preferences.color_scheme);
    tray_.setIcon(QApplication::windowIcon());
    tray_menu_.setObjectName("trayMenu");
    tray_menu_.setAttribute(Qt::WA_TranslucentBackground);
    const auto with_icon = [](QAction *action, ToolbarIcon icon) {
        action->setData(static_cast<int>(icon));
        action->setIconVisibleInMenu(true);
        return action;
    };
    task_status_ = tray_menu_.addAction(QString{});
    task_status_->setEnabled(false);
    task_status_->setVisible(false);
    capture_action_ = with_icon(tray_menu_.addAction(tr("截屏"), this, &DesktopApp::capture), ToolbarIcon::rectangle);
    with_icon(tray_menu_.addAction(tr("图片工作台…"), this, &DesktopApp::show_image_selection), ToolbarIcon::image);
    with_icon(tray_menu_.addAction(tr("设置…"), this, &DesktopApp::settings), ToolbarIcon::settings);
    with_icon(tray_menu_.addAction(tr("清除全部贴图"), this, &close_all_pinned_images), ToolbarIcon::trash);
    tray_menu_.addSeparator();
    with_icon(tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit), ToolbarIcon::close);
    update_tray_appearance();
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, &DesktopApp::update_tray_appearance,
            Qt::QueuedConnection);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("AkOCR 截屏"));
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            capture();
        }
    });
    connect(&jobs_, &DesktopJobs::completed, this,
            [this](const QString &text, const QString &error, const QImage &image, qsizetype skipped) {
        task_status_->setVisible(false);
        tray_.setToolTip(tr("AkOCR 截屏"));
        const bool image_task = pending_task_ == DesktopTask::translate_image;
        auto title = pending_task_ == DesktopTask::recognize ? tr("识别结果") : tr("翻译结果");
        auto content = text.isEmpty() && !image_task ? tr("没有识别到文字。") : text;
        if (!error.isEmpty()) {
            title = image_task ? tr("译图失败") : tr("处理失败");
            content = error;
        }
        if (pending_selection_) {
            auto *selection = pending_selection_;
            pending_selection_ = nullptr;
            selection->show_result(pending_task_, title, content, image, skipped, !error.isEmpty());
            return;
        }
        if (image_task && image.isNull() && error.isEmpty()) {
            title = tr("译图失败");
            content = image_translation_failure_message(!text.isEmpty(), skipped);
        }
        const bool activate = capture_overlays_.isEmpty() && !QApplication::activeModalWidget();
        auto *selection_jobs = pending_task_ == DesktopTask::recognize && error.isEmpty() && !text.isEmpty()
            ? &jobs_ : nullptr;
        result_window_ = show_result(title, content, activate, pending_image_, image, skipped,
                                     result_window_.data(), selection_jobs);
        pending_image_ = {};
    });
    qApp->installNativeEventFilter(this);
    tray_.show();
    magnifier_hold_timer_.setSingleShot(true);
    connect(&magnifier_hold_timer_, &QTimer::timeout, this, &DesktopApp::show_magnifier);
    if (!set_hotkey(preferences.hotkey)) {
        tray_.showMessage(tr("快捷键已被占用"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
    }
    const bool conflict = magnifier_conflicts(preferences);
    apply_magnifier_settings(preferences.magnifier_enabled && !conflict, preferences.magnifier_mode,
                             preferences.magnifier_hotkey);
    if (conflict) {
        tray_.showMessage(tr("放大镜快捷键与截屏快捷键相同"), tr("打开设置修改放大镜快捷键后即可使用。"),
                          QSystemTrayIcon::Warning);
    }
}

void DesktopApp::update_tray_appearance() {
    const bool dark = DesktopTheme::instance().uses_dark_colors(tray_menu_);
    const auto muted = dark ? "#aebbd3" : "#566582";
    tray_menu_.setStyleSheet(QStringLiteral(
        "#trayMenu { background: %1; color: %3; border: 1px solid %2; border-radius: 8px; padding: 5px; min-width: 160px; }"
        "#trayMenu::item { padding: 5px 12px 5px 31px; min-height: 20px; border-radius: 5px; }"
        "#trayMenu::item:selected { background: %5; color: %6; }"
        "#trayMenu::item:disabled { color: %4; background: transparent; }"
        "#trayMenu::icon { left: 8px; }"
        "#trayMenu::separator { height: 1px; background: %2; margin: 4px 7px; }"
    ).arg(dark ? "#252e44" : "#fcfcff", dark ? "#46526d" : "#d9e1ee", dark ? "#e7ebf6" : "#26334e",
          muted, dark ? "#343f6c" : "#e8ecff", dark ? "#c4cdff" : "#4254b2"));
    for (auto *action : tray_menu_.actions()) {
        if (action->data().isValid()) {
            const auto icon = static_cast<ToolbarIcon>(action->data().toInt());
            action->setIcon(desktop_toolbar_icon(icon, QColor(muted), QColor(muted)));
        }
    }
}

DesktopApp::~DesktopApp() {
    unregister_single_hotkey();
    unregister_keyboard_listener();
    cancel_magnifier_show();
    qApp->removeNativeEventFilter(this);
    for (const auto &overlay : capture_overlays_) {
        delete overlay.data();
    }
    delete image_selection_;
    delete result_window_.data();
}

bool DesktopApp::nativeEventFilter(const QByteArray &type, void *message, qintptr *) {
    if (type != "windows_dispatcher_MSG" && type != "windows_generic_MSG") {
        return false;
    }
    const auto &event = *static_cast<MSG *>(message);
    if (event.message == WM_HOTKEY && active_hotkey_ && event.wParam == static_cast<WPARAM>(active_hotkey_)) {
        if (!QApplication::activeModalWidget()) {
            QTimer::singleShot(0, this, &DesktopApp::capture);
        }
        return true;
    }
    if (event.message == WM_INPUT && keyboard_window_ &&
        event.hwnd == reinterpret_cast<HWND>(keyboard_window_->winId())) {
        RAWINPUT input{};
        UINT size = sizeof(input);
        const auto copied = GetRawInputData(reinterpret_cast<HRAWINPUT>(event.lParam), RID_INPUT, &input, &size,
                                            sizeof(RAWINPUTHEADER));
        if (copied != UINT(-1) && copied >= sizeof(RAWINPUTHEADER) + sizeof(RAWKEYBOARD) &&
            input.header.dwType == RIM_TYPEKEYBOARD) {
            const auto &key = input.data.keyboard;
            const auto virtual_key = chord_virtual_key(key);
            const bool pressed = !(key.Flags & RI_KEY_BREAK);
            const bool triggered = chord_state_.update(hotkey_, virtual_key, pressed);
            if (triggered && !QApplication::activeModalWidget()) {
                QTimer::singleShot(0, this, &DesktopApp::capture);
            }
            handle_magnifier_key(virtual_key, pressed);
        }
    }
    return false;
}

void DesktopApp::unregister_single_hotkey() {
    if (active_hotkey_) {
        UnregisterHotKey(nullptr, active_hotkey_);
        active_hotkey_ = 0;
    }
}

void DesktopApp::unregister_keyboard_listener() {
    if (keyboard_window_) {
        const RAWINPUTDEVICE keyboard{0x01, 0x06, RIDEV_REMOVE, nullptr};
        RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard));
        keyboard_window_.reset();
    }
}

bool DesktopApp::ensure_keyboard_listener() {
    if (keyboard_window_) {
        return true;
    }
    auto window = std::make_unique<QWindow>();
    const RAWINPUTDEVICE keyboard{0x01, 0x06, RIDEV_INPUTSINK, reinterpret_cast<HWND>(window->winId())};
    if (!RegisterRawInputDevices(&keyboard, 1, sizeof(keyboard))) {
        return false;
    }
    keyboard_window_ = std::move(window);
    return true;
}

bool DesktopApp::sync_keyboard_listener() {
    if (hotkey_.has_second_key() || magnifier_enabled_) {
        return ensure_keyboard_listener();
    }
    if (keyboard_window_) {
        unregister_keyboard_listener();
        chord_state_ = {};
        magnifier_state_.reset();
    }
    return true;
}

bool DesktopApp::set_hotkey(const CaptureShortcut &shortcut) {
    if (!shortcut.is_valid()) {
        return false;
    }
    if (shortcut.has_second_key()) {
        if (!ensure_keyboard_listener()) {
            return false;
        }
        unregister_single_hotkey();
        chord_state_ = {};
    } else if (!active_hotkey_ || shortcut.first != hotkey_.first) {
        const auto key = shortcut.first.key();
        const auto modifiers = shortcut.first.keyboardModifiers();
        UINT native_modifiers = MOD_NOREPEAT;
        if (modifiers.testFlag(Qt::ControlModifier)) native_modifiers |= MOD_CONTROL;
        if (modifiers.testFlag(Qt::AltModifier)) native_modifiers |= MOD_ALT;
        if (modifiers.testFlag(Qt::ShiftModifier)) native_modifiers |= MOD_SHIFT;
        if (modifiers.testFlag(Qt::MetaModifier)) native_modifiers |= MOD_WIN;
        const UINT native_key = key >= Qt::Key_F1 && key <= Qt::Key_F12 ? VK_F1 + key - Qt::Key_F1 : key;
        const int next = active_hotkey_ == 1 ? 2 : 1;
        if (!RegisterHotKey(nullptr, next, native_modifiers, native_key)) {
            return false;
        }
        unregister_single_hotkey();
        active_hotkey_ = next;
        chord_state_ = {};
    }
    hotkey_ = shortcut;
    const auto label = tr("截屏  %1").arg(shortcut.display_text());
    capture_action_->setText(label);
    tray_.setToolTip("AkOCR  " + label);
    return sync_keyboard_listener();
}

void DesktopApp::apply_magnifier_settings(bool enabled, MagnifierMode mode, const CaptureShortcut &shortcut) {
    cancel_magnifier_show();
    magnifier_state_.reset();
    magnifier_enabled_ = enabled && shortcut.is_valid();
    magnifier_mode_ = mode;
    magnifier_hotkey_ = shortcut;
    sync_keyboard_listener();
}

void DesktopApp::cancel_magnifier_show() {
    magnifier_hold_timer_.stop();
    if (magnifier_) {
        magnifier_->end();
    }
}

void DesktopApp::handle_magnifier_key(unsigned int virtual_key, bool pressed) {
    if (!magnifier_enabled_) {
        return;
    }
    const auto change = magnifier_state_.update(magnifier_hotkey_, virtual_key, pressed);
    if (magnifier_mode_ == MagnifierMode::toggle) {
        if (change == HoldShortcutState::Change::started) {
            if (magnifier_ && magnifier_->active()) {
                cancel_magnifier_show();
            } else {
                show_magnifier();
            }
        }
        return;
    }
    if (change == HoldShortcutState::Change::started) {
        if (!magnifier_hold_timer_.isActive()) {
            magnifier_hold_timer_.start(magnifier_hold_delay_ms);
        }
    } else if (change == HoldShortcutState::Change::ended) {
        cancel_magnifier_show();
    }
}

void DesktopApp::show_magnifier() {
    if (!magnifier_enabled_ || !magnifier_state_.held()) {
        return;
    }
    if (!magnifier_) {
        magnifier_ = std::make_unique<DesktopMagnifier>();
    }
    magnifier_->begin();
}

void DesktopApp::capture() {
    if (QApplication::activeModalWidget()) {
        return;
    }
    if (!capture_overlays_.isEmpty()) {
        activate_capture();
        return;
    }
    QTimer::singleShot(0, this, [this] {
        if (!capture_overlays_.isEmpty() || QApplication::activeModalWidget()) {
            return;
        }
        const auto color_format = DesktopSettings::load().capture_color_format;
        QList<QRect> window_frames;
        EnumWindows(collect_capture_window, reinterpret_cast<LPARAM>(&window_frames));
        // Grab all screens before any overlay can appear in a screenshot.
        for (auto *screen : QGuiApplication::screens()) {
            auto screenshot = screen->grabWindow(0).toImage();
            if (screenshot.isNull()) {
                continue;
            }
            auto *overlay = new CaptureOverlay(*screen, std::move(screenshot), color_format, window_frames);
            capture_overlays_.append(overlay);
            connect(overlay, &CaptureOverlay::dismissed, this, [this, overlay] {
                if (capture_overlays_.contains(overlay)) {
                    close_capture(overlay);
                }
            });
            connect(overlay, &CaptureOverlay::selection_started, this, [this, overlay] {
                for (const auto &other : capture_overlays_) {
                    if (other && other != overlay) {
                        other->clear_selection();
                    }
                }
            });
            connect(overlay, &CaptureOverlay::color_copy_requested, this, [this] {
                for (const auto &candidate : capture_overlays_) {
                    if (candidate && candidate->copy_color()) {
                        break;
                    }
                }
            });
            connect(overlay, &CaptureOverlay::saving_changed, this, [this, overlay](bool saving) {
                for (const auto &other : capture_overlays_) {
                    if (other && other != overlay) {
                        other->setVisible(!saving);
                    }
                }
            });
            connect(overlay, &CaptureOverlay::task_requested, this, [this](DesktopTask task, const QImage &image) {
                if (submit_image(image, task)) {
                    close_capture();
                    result_window_ = show_task_progress(task, result_window_.data());
                }
            });
        }
        if (capture_overlays_.isEmpty()) {
            tray_.showMessage(tr("无法截取屏幕"), tr("请解锁桌面后重试。"), QSystemTrayIcon::Warning);
            return;
        }
        for (const auto &overlay : capture_overlays_) {
            overlay->show();
        }
        activate_capture();
    });
}

void DesktopApp::activate_capture() {
    const auto *screen = QGuiApplication::screenAt(QCursor::pos());
    CaptureOverlay *target = nullptr;
    for (const auto &overlay : capture_overlays_) {
        if (overlay && overlay->isVisible()) {
            if (!target || overlay->screen() == screen) {
                target = overlay;
            }
        }
    }
    if (target) {
        target->raise();
        target->activateWindow();
        target->setFocus();
    }
}

void DesktopApp::close_capture(CaptureOverlay *dismissed) {
    const auto overlays = std::exchange(capture_overlays_, {});
    for (const auto &overlay : overlays) {
        if (overlay && overlay != dismissed) {
            overlay->close();
        }
    }
}

bool DesktopApp::submit_image(const QImage &image, DesktopTask task, ImageSelectionWindow *selection) {
    const auto settings = DesktopSettings::load();
    const auto availability = check_task_availability(settings);
    if (selection) {
        selection->update_task_availability(availability);
    } else {
        for (const auto &overlay : capture_overlays_) {
            if (auto *panel = overlay ? overlay->findChild<CapturePanel *>() : nullptr) {
                panel->update_task_availability(availability);
            }
        }
    }
    if (!availability.reason(task).isEmpty()) {
        return false;
    }
    if (!jobs_.submit(image, task, settings)) {
        if (selection) {
            selection->show_busy();
        } else {
            tray_.showMessage(tr("正在处理"), tr("当前任务结束后可以提交新的图片。"));
        }
        return false;
    }
    pending_task_ = task;
    pending_image_ = !selection && task == DesktopTask::translate_image ? image : QImage{};
    pending_selection_ = selection;
    const auto status = task_progress_title(task);
    task_status_->setText(status);
    task_status_->setVisible(true);
    tray_.setToolTip(tr("AkOCR · %1").arg(status));
    if (selection) {
        selection->begin_task(task);
    }
    return true;
}

void DesktopApp::show_image_selection() {
    if (auto *modal = QApplication::activeModalWidget()) {
        modal->raise();
        modal->activateWindow();
        return;
    }
    close_capture();
    if (!image_selection_) {
        auto *window = new ImageSelectionWindow;
        image_selection_ = window;
        connect(window, &ImageSelectionWindow::task_requested, this, [this, window](DesktopTask task, const QImage &image) {
            submit_image(image, task, window);
        });
    }
    if (image_selection_->isMinimized()) {
        image_selection_->showNormal();
    } else {
        image_selection_->show();
    }
    image_selection_->update_task_availability(check_task_availability(DesktopSettings::load()));
    image_selection_->raise();
    image_selection_->activateWindow();
}

void DesktopApp::open_image(const QString &path) {
    show_image_selection();
    if (image_selection_) {
        image_selection_->load_image(path);
    }
}

void DesktopApp::settings() {
    if (auto *modal = QApplication::activeModalWidget()) {
        if (modal->isMinimized()) {
            modal->setWindowState(modal->windowState() & ~Qt::WindowMinimized);
        }
        modal->raise();
        modal->activateWindow();
        return;
    }
    const auto initial_preferences = DesktopSettings::load();
    auto pin_image_glow = initial_preferences.pin_image_glow;
    DesktopSettingsDialog dialog(initial_preferences, jobs_, startup_settings::enabled());
    connect(&dialog, &DesktopSettingsDialog::theme_preview_requested, &DesktopTheme::instance(), &DesktopTheme::apply);
    connect(&dialog, &DesktopSettingsDialog::hotkey_recording_changed, this, [this](bool recording) {
        if (recording) {
            unregister_single_hotkey();
            unregister_keyboard_listener();
            chord_state_ = {};
            magnifier_state_.reset();
            cancel_magnifier_show();
        } else {
            const auto saved = DesktopSettings::load();
            if (!set_hotkey(saved.hotkey)) {
                tray_.showMessage(tr("无法启用截屏快捷键"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
            }
            const bool conflict = magnifier_conflicts(saved);
            apply_magnifier_settings(saved.magnifier_enabled && !conflict, saved.magnifier_mode, saved.magnifier_hotkey);
        }
    });
    // A registered shortcut can consume its final key before the recorder sees it.
    unregister_single_hotkey();
    connect(&dialog, &DesktopSettingsDialog::save_requested, this, [this, &dialog, &pin_image_glow](bool start_service) {
        const auto preferences = dialog.preferences();
        if (preferences.magnifier_enabled && preferences.magnifier_hotkey.is_valid() &&
            preferences.magnifier_hotkey.to_string() == preferences.hotkey.to_string()) {
            QMessageBox::warning(&dialog, tr("放大镜快捷键"), tr("放大镜的快捷键不能与截屏快捷键相同，请换一个组合。"));
            dialog.focus_magnifier_hotkey();
            return;
        }
        const auto previous_hotkey = hotkey_;
        if (!set_hotkey(preferences.hotkey)) {
            QMessageBox::warning(&dialog, tr("截屏快捷键"), tr("快捷键被占用或不受支持。可尝试 Ctrl+Alt+A、Ctrl+A+B 或功能键。"));
            dialog.focus_hotkey();
            return;
        }
        if (!startup_settings::set_enabled(dialog.launch_at_login())) {
            set_hotkey(previous_hotkey);
            unregister_single_hotkey();
            QMessageBox::warning(&dialog, tr("开机自启"), tr("无法保存 Windows 启动设置。"));
            dialog.focus_startup();
            return;
        }
        preferences.save();
        dialog.show_saved();
        apply_magnifier_settings(preferences.magnifier_enabled, preferences.magnifier_mode, preferences.magnifier_hotkey);
        if (pin_image_glow != preferences.pin_image_glow) {
            pin_image_glow = preferences.pin_image_glow;
            set_pinned_image_glow(pin_image_glow);
        }
        if (start_service) {
            unregister_single_hotkey();
            dialog.start_service();
        }
    });
    dialog.exec();
    const auto settings = DesktopSettings::load();
    DesktopTheme::instance().apply(settings.color_scheme);
    const auto availability = check_task_availability(settings);
    if (image_selection_) {
        image_selection_->update_task_availability(availability);
    }
    for (const auto &overlay : capture_overlays_) {
        if (auto *panel = overlay ? overlay->findChild<CapturePanel *>() : nullptr) {
            panel->update_task_availability(availability);
        }
    }
    if (!set_hotkey(settings.hotkey)) {
        tray_.showMessage(tr("无法启用截屏快捷键"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
    }
    const bool conflict = magnifier_conflicts(settings);
    apply_magnifier_settings(settings.magnifier_enabled && !conflict, settings.magnifier_mode, settings.magnifier_hotkey);
}
