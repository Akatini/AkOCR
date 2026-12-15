#pragma once

#include <QAbstractNativeEventFilter>
#include <QImage>
#include <QMenu>
#include <QObject>
#include <QPointer>
#include <QSystemTrayIcon>

class CaptureOverlay;
class CapturePanel;

class DesktopApp final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    DesktopApp();
    ~DesktopApp() override;
    void capture();

private:
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;
    void show_actions(const QImage &image, const QRect &area);
    void open_image();

    QSystemTrayIcon tray_;
    QMenu tray_menu_;
    QPointer<CaptureOverlay> overlay_;
    QPointer<CapturePanel> actions_;
    bool hotkey_registered_ = false;
};
