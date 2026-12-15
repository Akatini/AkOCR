#include "desktop_app.h"

#include "capture_overlay.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QTimer>

namespace {

constexpr int capture_hotkey = 1;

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
    tray_menu_.addAction(tr("截屏  Ctrl+Alt+A"), this, &DesktopApp::capture);
    tray_menu_.addSeparator();
    tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("ak_ocr 截屏  Ctrl+Alt+A"));
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            capture();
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
        overlay_->show();
        overlay_->raise();
        overlay_->activateWindow();
        overlay_->setFocus();
    });
}

void DesktopApp::show_actions(const QImage &image, const QRect &area) {
    delete actions_.data();
    auto *bar = new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    bar->setAttribute(Qt::WA_DeleteOnClose);
    actions_ = bar;
    auto *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(4);
    const auto button = [&](const QString &label) {
        auto *control = new QPushButton(label, bar);
        layout->addWidget(control);
        return control;
    };
    connect(button(tr("复制")), &QPushButton::clicked, bar, [bar, image] {
        QApplication::clipboard()->setImage(image);
        bar->close();
    });
    connect(button(tr("保存")), &QPushButton::clicked, bar, [bar, image] {
        const auto path = QFileDialog::getSaveFileName(bar, tr("保存截图"), tr("截图.png"), tr("PNG 图像 (*.png)"));
        if (!path.isEmpty() && !image.save(path, "PNG")) {
            QMessageBox::warning(bar, tr("保存截图"), tr("无法写入图片。"));
        }
    });
    connect(button(tr("关闭")), &QPushButton::clicked, bar, &QWidget::close);
    bar->setStyleSheet("QWidget { background: #f8faff; }"
                       "QPushButton { background: transparent; border: 0; border-radius: 5px; padding: 6px 12px; }"
                       "QPushButton:hover { background: #dceafd; }"
                       "QPushButton:focus { border: 1px solid #3981e5; }");
    bar->adjustSize();
    const auto *screen = QGuiApplication::screenAt(area.center());
    const auto space = (screen ? screen : QGuiApplication::primaryScreen())->availableGeometry();
    const int x = qBound(space.left(), area.right() - bar->width() + 1, qMax(space.left(), space.right() - bar->width() + 1));
    const int y = area.bottom() + bar->height() + 8 <= space.bottom()
        ? area.bottom() + 8 : qMax(space.top(), area.top() - bar->height() - 8);
    bar->move(x, y);
    bar->show();
    bar->activateWindow();
}
