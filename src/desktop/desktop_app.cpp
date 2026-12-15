#include "desktop_app.h"

#include "capture_overlay.h"
#include "capture_panel.h"
#include "result_window.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QFileDialog>
#include <QImageReader>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>
#include <QTimer>

namespace {

constexpr int capture_hotkey = 1;

std::filesystem::path model_directory() {
    QDir root(QCoreApplication::applicationDirPath());
    if (!root.exists("assets/models")) {
        root.cdUp();
    }
    return std::filesystem::path(root.filePath("assets/models").toStdWString());
}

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

DesktopApp::DesktopApp() : jobs_(model_directory()) {
    tray_.setIcon(tray_icon());
    tray_menu_.addAction(tr("截屏  Ctrl+Alt+A"), this, &DesktopApp::capture);
    tray_menu_.addAction(tr("打开图片…"), this, &DesktopApp::choose_image);
    tray_menu_.addSeparator();
    tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("ak_ocr 截屏  Ctrl+Alt+A"));
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            capture();
        }
    });
    connect(&jobs_, &DesktopJobs::completed, this, [this](const QString &text, const QString &error) {
        if (pending_) {
            pending_->set_busy(false);
        }
        if (!error.isEmpty()) {
            show_text_result(tr("识别失败"), error, !overlay_);
        } else {
            show_text_result(tr("识别结果"), text.isEmpty() ? tr("没有识别到文字。") : text, !overlay_);
        }
    });
    qApp->installNativeEventFilter(this);
    hotkey_registered_ = RegisterHotKey(nullptr, capture_hotkey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'A');
    tray_.show();
    if (!hotkey_registered_) {
        tray_.showMessage(tr("快捷键已被占用"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
    }
}

DesktopApp::~DesktopApp() {
    if (hotkey_registered_) {
        UnregisterHotKey(nullptr, capture_hotkey);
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
    if (event.message == WM_HOTKEY && event.wParam == capture_hotkey) {
        QTimer::singleShot(0, this, &DesktopApp::capture);
        return true;
    }
    return false;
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
    if (actions_) {
        actions_->hide();
    }
    QTimer::singleShot(60, this, [this] {
        if (overlay_) {
            return;
        }
        auto *screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen) {
            screen = QGuiApplication::primaryScreen();
        }
        const auto screenshot = screen ? screen->grabWindow(0).toImage() : QImage{};
        if (screenshot.isNull()) {
            tray_.showMessage(tr("无法截取屏幕"), tr("请解锁桌面后重试。"), QSystemTrayIcon::Warning);
            if (actions_) {
                actions_->show();
            }
            return;
        }
        overlay_ = new CaptureOverlay(*screen, screenshot);
        connect(overlay_, &CaptureOverlay::captured, this, &DesktopApp::show_actions);
        connect(overlay_, &QObject::destroyed, this, [this] {
            if (actions_ && !actions_->isVisible()) {
                actions_->show();
            }
        });
        overlay_->show();
        overlay_->raise();
        overlay_->activateWindow();
        overlay_->setFocus();
    });
}

void DesktopApp::show_actions(const QImage &image, const QRect &area) {
    delete actions_.data();
    actions_ = new CapturePanel(image, area);
    auto *panel = actions_.data();
    connect(panel, &CapturePanel::recognize_requested, this, [this, panel] {
        if (jobs_.recognize(panel->image())) {
            pending_ = panel;
            panel->set_busy(true);
        } else {
            tray_.showMessage(tr("正在识别"), tr("当前任务结束后可以提交新的图片。"));
        }
    });
    actions_->show();
    actions_->activateWindow();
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
