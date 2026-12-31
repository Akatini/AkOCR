#pragma once

#include <QAbstractNativeEventFilter>
#include <QImage>
#include <QList>
#include <QMenu>
#include <QObject>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QTimer>

#include <memory>

#include "desktop_jobs.h"

class CaptureOverlay;
class DesktopMagnifier;
class ImageSelectionWindow;
class QDialog;
class QWindow;

class DesktopApp final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    DesktopApp();
    ~DesktopApp() override;
    void capture();
    void open_image(const QString &path);

private:
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;
    bool submit_image(const QImage &image, DesktopTask task, ImageSelectionWindow *selection = nullptr);
    void activate_capture();
    void close_capture(CaptureOverlay *dismissed = nullptr);
    void show_image_selection();
    void update_tray_appearance();
    void settings();
    bool set_hotkey(const CaptureShortcut &shortcut);
    void unregister_single_hotkey();
    void unregister_keyboard_listener();
    bool ensure_keyboard_listener();
    bool sync_keyboard_listener();
    void apply_magnifier_settings(bool enabled, MagnifierMode mode, const CaptureShortcut &shortcut);
    void cancel_magnifier_show();
    void handle_magnifier_key(unsigned int virtual_key, bool pressed);
    void show_magnifier();

    QSystemTrayIcon tray_;
    QMenu tray_menu_;
    QAction *capture_action_ = nullptr;
    QAction *task_status_ = nullptr;
    QList<QPointer<CaptureOverlay>> capture_overlays_;
    ImageSelectionWindow *image_selection_ = nullptr;
    ImageSelectionWindow *pending_selection_ = nullptr;
    QPointer<QDialog> result_window_;
    DesktopJobs jobs_;
    QImage pending_image_;
    DesktopTask pending_task_ = DesktopTask::recognize;
    int active_hotkey_ = 0;
    CaptureShortcut hotkey_;
    CaptureChordState chord_state_;
    std::unique_ptr<QWindow> keyboard_window_;
    std::unique_ptr<DesktopMagnifier> magnifier_;
    QTimer magnifier_hold_timer_;
    CaptureShortcut magnifier_hotkey_;
    HoldShortcutState magnifier_state_;
    bool magnifier_enabled_ = false;
    MagnifierMode magnifier_mode_ = MagnifierMode::toggle;
};
