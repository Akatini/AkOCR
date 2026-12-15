#include "desktop_app.h"

#include "capture_overlay.h"
#include "capture_panel.h"
#include "result_window.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QImageReader>
#include <QFormLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QPainter>
#include <QScreen>
#include <QSettings>
#include <QSpinBox>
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
    tray_menu_.addAction(tr("设置…"), this, &DesktopApp::settings);
    tray_menu_.addSeparator();
    tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("ak_ocr 截屏  Ctrl+Alt+A"));
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            capture();
        }
    });
    connect(&jobs_, &DesktopJobs::completed, this,
            [this](const QString &text, const QString &error, const QImage &image, qsizetype skipped) {
        if (pending_) {
            pending_->set_busy(false);
        }
        if (!error.isEmpty()) {
            const auto message = error.contains("WinHTTP") && pending_task_ != DesktopTask::recognize
                ? tr("请检查设置中的端口和本机 llama-server。\n\n") + error : error;
            show_result(tr("处理失败"), message, !overlay_);
        } else {
            const auto title = pending_task_ == DesktopTask::recognize ? tr("识别结果") : tr("翻译结果");
            show_result(title, text.isEmpty() ? tr("没有识别到文字。") : text, !overlay_,
                        pending_image_, image, skipped);
        }
        pending_image_ = {};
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
    connect(panel, &CapturePanel::task_requested, this, [this, panel](DesktopTask task) {
        const QSettings preferences;
        const auto language = preferences.value("translation/language", tr("简体中文")).toString();
        const auto port = preferences.value("translation/port", 8080).toInt();
        if (jobs_.submit(panel->image(), task, language, port)) {
            pending_ = panel;
            pending_task_ = task;
            pending_image_ = task == DesktopTask::translate_image ? panel->image() : QImage{};
            panel->set_busy(true);
        } else {
            tray_.showMessage(tr("正在处理"), tr("当前任务结束后可以提交新的图片。"));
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

void DesktopApp::settings() {
    QSettings preferences;
    QDialog dialog;
    dialog.setWindowTitle(tr("ak_ocr 设置"));
    auto *form = new QFormLayout(&dialog);
    auto *language = new QComboBox(&dialog);
    language->setEditable(true);
    language->addItems({tr("简体中文"), tr("繁體中文"), tr("英语"), tr("日语"), tr("韩语"), tr("法语"), tr("德语")});
    language->setCurrentText(preferences.value("translation/language", tr("简体中文")).toString());
    form->addRow(tr("目标语言"), language);
    auto *port = new QSpinBox(&dialog);
    port->setRange(1, 65535);
    port->setValue(preferences.value("translation/port", 8080).toInt());
    port->setToolTip(tr("本机 llama-server 的监听端口"));
    form->addRow(tr("本地翻译端口"), port);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!language->currentText().trimmed().isEmpty()) {
            dialog.accept();
        } else {
            language->setFocus();
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        preferences.setValue("translation/language", language->currentText().trimmed());
        preferences.setValue("translation/port", port->value());
    }
}
