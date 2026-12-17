#include "desktop_app.h"
#include "desktop_settings.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QMessageBox>
#include <QTimer>

#include <memory>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName("Akatini");
    app.setApplicationName("ak_ocr");
    app.setQuitOnLastWindowClosed(false);
    const std::unique_ptr<void, decltype(&CloseHandle)> instance(
        CreateMutexW(nullptr, FALSE, L"Local\\Akatini.ak_ocr.desktop"), CloseHandle);
    const auto mutex_error = GetLastError();
    if (mutex_error == ERROR_ALREADY_EXISTS) {
        QMessageBox::information(nullptr, QObject::tr("ak_ocr"), QObject::tr("程序已在托盘运行。"));
        return 0;
    }
    if (!instance || !QSystemTrayIcon::isSystemTrayAvailable()) {
        QMessageBox::warning(nullptr, QObject::tr("ak_ocr"), QObject::tr("无法启动桌面托盘。"));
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
