#include "app_icon_resource.h"
#include "desktop_app.h"
#include "desktop_settings.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QIcon>
#include <QImage>
#include <QMessageBox>
#include <QPixmap>
#include <QTimer>

#include <memory>

namespace {

QIcon load_app_icon() {
    QIcon icon;
    const auto module = GetModuleHandleW(nullptr);
    constexpr int sizes[] = {16, 20, 24, 32, 40, 48, 64, 96, 128, 256};
    for (int size : sizes) {
        const auto handle = static_cast<HICON>(
            LoadImageW(module, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, size, size, 0));
        if (handle) {
            icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(handle)));
            DestroyIcon(handle);
        }
    }
    return icon;
}

} // namespace

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName("Akatini");
    // QSettings uses the original application name to locate saved preferences.
    app.setApplicationName("ak_ocr");
    app.setApplicationDisplayName("AkOCR");
    app.setWindowIcon(load_app_icon());
    app.setQuitOnLastWindowClosed(false);
    const std::unique_ptr<void, decltype(&CloseHandle)> instance(
        CreateMutexW(nullptr, FALSE, L"Local\\Akatini.ak_ocr.desktop"), CloseHandle);
    const auto mutex_error = GetLastError();
    if (mutex_error == ERROR_ALREADY_EXISTS) {
        QMessageBox::information(nullptr, app.applicationDisplayName(), QObject::tr("程序已在托盘运行。"));
        return 0;
    }
    if (!instance || !QSystemTrayIcon::isSystemTrayAvailable()) {
        QMessageBox::warning(nullptr, app.applicationDisplayName(), QObject::tr("无法启动桌面托盘。"));
        return 1;
    }
    if (const auto failed = DesktopSettings::migrate_ocr_config(app.applicationDirPath()); !failed.isEmpty()) {
        QMessageBox::warning(nullptr, QObject::tr("OCR 配置"), QObject::tr("无法迁移旧配置到 %1").arg(failed));
    }
    DesktopApp desktop;
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "--image") {
        QTimer::singleShot(0, &desktop, [&desktop, path = args[2]] { desktop.open_image(path); });
    } else if (args.contains("--capture")) {
        QTimer::singleShot(0, &desktop, &DesktopApp::capture);
    }
    return app.exec();
}
