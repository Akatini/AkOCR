#pragma once

#include <QAbstractNativeEventFilter>
#include <QImage>
#include <QMenu>
#include <QObject>
#include <QPointer>
#include <QSystemTrayIcon>

#include "desktop_jobs.h"

class CaptureOverlay;
class CapturePanel;

class DesktopApp final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    DesktopApp();
    ~DesktopApp() override;
    void capture();
    void open_image(const QString &path);

private:
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;
    void show_actions(const QImage &image, const QRect &area);
    bool submit_image(const QImage &image, DesktopTask task);
    void choose_image();
    void settings();
    bool set_hotkey(const QKeySequence &sequence);

    QSystemTrayIcon tray_;
    QMenu tray_menu_;
    QAction *capture_action_ = nullptr;
    QPointer<CaptureOverlay> overlay_;
    QPointer<CapturePanel> actions_;
    DesktopJobs jobs_;
    QImage pending_image_;
    DesktopTask pending_task_ = DesktopTask::recognize;
    int active_hotkey_ = 0;
    QKeySequence hotkey_;
};
