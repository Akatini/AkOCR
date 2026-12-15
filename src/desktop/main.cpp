#include "desktop_app.h"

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
    DesktopApp desktop;
    if (app.arguments().contains("--capture")) {
        QTimer::singleShot(0, &desktop, &DesktopApp::capture);
    }
    return app.exec();
}
