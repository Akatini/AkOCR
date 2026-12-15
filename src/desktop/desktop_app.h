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
    void choose_image();
    void settings();

    QSystemTrayIcon tray_;
    QMenu tray_menu_;
    QPointer<CaptureOverlay> overlay_;
    QPointer<CapturePanel> actions_;
    QPointer<CapturePanel> pending_;
    DesktopJobs jobs_;
    QImage pending_image_;
    DesktopTask pending_task_ = DesktopTask::recognize;
    bool hotkey_registered_ = false;
};
