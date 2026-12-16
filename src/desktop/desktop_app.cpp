#include "desktop_app.h"

#include "capture_overlay.h"
#include "capture_panel.h"
#include "result_window.h"

#include <QtCore/qt_windows.h>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCursor>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QImageReader>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QPainter>
#include <QScreen>
#include <QSpinBox>
#include <QTimer>

#include <utility>

namespace {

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
    capture_action_ = tray_menu_.addAction(tr("截屏"), this, &DesktopApp::capture);
    tray_menu_.addAction(tr("打开图片…"), this, &DesktopApp::choose_image);
    tray_menu_.addAction(tr("打开剪贴板图片"), this, [this] {
        const auto image = QApplication::clipboard()->image();
        if (image.isNull()) {
            tray_.showMessage(tr("剪贴板图片"), tr("剪贴板中没有图片。"));
            return;
        }
        show_actions(image, QRect(QCursor::pos(), QSize(1, 1)));
    });
    tray_menu_.addAction(tr("设置…"), this, &DesktopApp::settings);
    tray_menu_.addSeparator();
    tray_menu_.addAction(tr("退出"), qApp, &QApplication::quit);
    tray_.setContextMenu(&tray_menu_);
    tray_.setToolTip(tr("ak_ocr 截屏"));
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
    connect(&jobs_, &DesktopJobs::translation_service_checked, this, [this](quint16 port, const QString &error) {
        if (error.isEmpty()) {
            tray_.showMessage(tr("本地翻译服务已就绪"), tr("127.0.0.1:%1").arg(port));
        } else {
            show_result(tr("翻译服务启动或连接失败"), error, !overlay_);
        }
    });
    qApp->installNativeEventFilter(this);
    tray_.show();
    if (!set_hotkey(DesktopSettings::load().hotkey)) {
        tray_.showMessage(tr("快捷键已被占用"), tr("仍可通过托盘菜单开始截屏。"), QSystemTrayIcon::Warning);
    }
}

DesktopApp::~DesktopApp() {
    if (active_hotkey_) {
        UnregisterHotKey(nullptr, active_hotkey_);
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
    if (event.message == WM_HOTKEY && active_hotkey_ && event.wParam == static_cast<WPARAM>(active_hotkey_)) {
        QTimer::singleShot(0, this, &DesktopApp::capture);
        return true;
    }
    return false;
}

bool DesktopApp::set_hotkey(const QKeySequence &sequence) {
    if (active_hotkey_ && sequence == hotkey_) {
        return true;
    }
    if (sequence.count() != 1) {
        return false;
    }
    const auto combination = sequence[0];
    const auto key = combination.key();
    const auto modifiers = combination.keyboardModifiers();
    UINT native_modifiers = MOD_NOREPEAT;
    if (modifiers.testFlag(Qt::ControlModifier)) native_modifiers |= MOD_CONTROL;
    if (modifiers.testFlag(Qt::AltModifier)) native_modifiers |= MOD_ALT;
    if (modifiers.testFlag(Qt::ShiftModifier)) native_modifiers |= MOD_SHIFT;
    if (modifiers.testFlag(Qt::MetaModifier)) native_modifiers |= MOD_WIN;
    UINT native_key = 0;
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        native_key = VK_F1 + key - Qt::Key_F1;
    } else if (native_modifiers != MOD_NOREPEAT &&
               ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))) {
        native_key = static_cast<UINT>(key);
    }
    const int next = active_hotkey_ == 1 ? 2 : 1;
    if (!native_key || !RegisterHotKey(nullptr, next, native_modifiers, native_key)) {
        return false;
    }
    if (active_hotkey_) {
        UnregisterHotKey(nullptr, active_hotkey_);
    }
    active_hotkey_ = next;
    hotkey_ = sequence;
    const auto label = tr("截屏  %1").arg(sequence.toString(QKeySequence::NativeText));
    capture_action_->setText(label);
    tray_.setToolTip("ak_ocr  " + label);
    return true;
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
    const bool hide_toolbar = actions_ && actions_->isVisible();
    if (hide_toolbar) {
        actions_->hide();
    }
    QTimer::singleShot(hide_toolbar ? 60 : 0, this, [this] {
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
        if (jobs_.submit(panel->image(), task, DesktopSettings::load())) {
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
    auto preferences = DesktopSettings::load();
    QDialog dialog;
    dialog.setWindowTitle(tr("ak_ocr 设置"));
    auto *form = new QFormLayout(&dialog);
    auto *backend = new QComboBox(&dialog);
    backend->addItems({tr("本地 OCR"), tr("腾讯云 OCR"), tr("多模态 OCR"), tr("多模态 OCR + 本地检测")});
    backend->setCurrentIndex(static_cast<int>(preferences.backend));
    backend->setToolTip(tr("云端选项会将当前图片发送给所选 OCR 服务。"));
    form->addRow(tr("识别后端"), backend);
    auto *device = new QComboBox(&dialog);
    device->addItems({tr("CPU"), tr("GPU（DirectML）"), tr("自动")});
    device->setCurrentIndex(static_cast<int>(preferences.device));
    form->addRow(tr("本地 OCR 设备"), device);
    const auto directory_field = [&](const QString &label, const QString &value) {
        auto *row = new QHBoxLayout;
        auto *path = new QLineEdit(value, &dialog);
        auto *choose = new QPushButton(tr("浏览…"), &dialog);
        connect(choose, &QPushButton::clicked, &dialog, [&, path, label] {
            const auto selected = QFileDialog::getExistingDirectory(&dialog, label, path->text());
            if (!selected.isEmpty()) {
                path->setText(selected);
            }
        });
        row->addWidget(path, 1);
        row->addWidget(choose);
        form->addRow(label, row);
        return path;
    };
    auto *models = directory_field(tr("OCR 模型目录"), preferences.models);
    auto *config = directory_field(tr("OCR 配置目录"), preferences.config);
    auto *provider = new QLineEdit(preferences.provider, &dialog);
    provider->setPlaceholderText(tr("留空使用 tencent 或 deepseek"));
    form->addRow(tr("云服务实例"), provider);
    const auto update_backend = [device, config, provider](int index) {
        device->setEnabled(index == 0);
        config->setEnabled(index != 0);
        provider->setEnabled(index != 0);
    };
    connect(backend, &QComboBox::currentIndexChanged, &dialog, update_backend);
    update_backend(backend->currentIndex());
    auto *language = new QComboBox(&dialog);
    language->setEditable(true);
    language->addItems({tr("简体中文"), tr("繁體中文"), tr("英语"), tr("日语"), tr("韩语"), tr("法语"), tr("德语")});
    language->setCurrentText(preferences.language);
    form->addRow(tr("目标语言"), language);
    auto *service = new QComboBox(&dialog);
    service->addItem(tr("应用启动本地模型"), static_cast<int>(DesktopTranslationMode::managed));
    service->addItem(tr("连接已有本地服务"), static_cast<int>(DesktopTranslationMode::existing));
    service->setCurrentIndex(service->findData(static_cast<int>(preferences.translation.mode)));
    form->addRow(tr("翻译服务"), service);
    const auto port_field = [&](const QString &label, int value) {
        auto *port = new QSpinBox(&dialog);
        port->setRange(1, 65535);
        port->setValue(value);
        form->addRow(label, port);
        return port;
    };
    auto *listen_port = port_field(tr("监听端口"), preferences.translation.listen_port);
    auto *existing_port = port_field(tr("连接端口"), preferences.translation.existing_port);
    const auto file_field = [&](const QString &label, const QString &value, const QString &filter) {
        auto *row = new QHBoxLayout;
        auto *path = new QLineEdit(value, &dialog);
        auto *choose = new QPushButton(tr("浏览…"), &dialog);
        connect(choose, &QPushButton::clicked, &dialog, [&, path, label, filter] {
            const auto selected = QFileDialog::getOpenFileName(&dialog, label, path->text(), filter);
            if (!selected.isEmpty()) {
                path->setText(selected);
            }
        });
        row->addWidget(path, 1);
        row->addWidget(choose);
        form->addRow(label, row);
        return std::pair{path, row};
    };
    const auto [model, model_row] = file_field(tr("翻译模型"), preferences.translation.model, tr("GGUF 模型 (*.gguf)"));
    const auto [server, server_row] = file_field(tr("服务程序"), preferences.translation.executable, tr("程序 (*.exe)"));
    server->setPlaceholderText(tr("留空使用随应用提供的 llama-server"));
    auto *shortcut = new QKeySequenceEdit(preferences.hotkey, &dialog);
    shortcut->setMaximumSequenceLength(1);
    form->addRow(tr("截屏快捷键"), shortcut);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    auto *start = buttons->addButton(tr("保存并启动"), QDialogButtonBox::ActionRole);
    const auto update_service = [&] {
        const bool managed = service->currentData().toInt() == static_cast<int>(DesktopTranslationMode::managed);
        form->setRowVisible(listen_port, managed);
        form->setRowVisible(existing_port, !managed);
        form->setRowVisible(model_row, managed);
        form->setRowVisible(server_row, managed);
        start->setText(managed ? tr("保存并启动") : tr("保存并连接"));
    };
    connect(service, &QComboBox::currentIndexChanged, &dialog, update_service);
    update_service();
    bool check_service = false;
    const auto accept_settings = [&](bool check) {
        if (language->currentText().trimmed().isEmpty()) {
            language->setFocus();
            return;
        }
        if (check && service->currentData().toInt() == static_cast<int>(DesktopTranslationMode::managed) &&
            model->text().trimmed().isEmpty()) {
            QMessageBox::warning(&dialog, tr("翻译模型"), tr("请选择 GGUF 模型。"));
            model->setFocus();
            return;
        }
        if (!set_hotkey(shortcut->keySequence())) {
            QMessageBox::warning(&dialog, tr("截屏快捷键"), tr("快捷键被占用或不受支持。请选择功能键，或带修饰键的字母和数字。"));
            return;
        }
        check_service = check;
        dialog.accept();
    };
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] { accept_settings(false); });
    connect(start, &QPushButton::clicked, &dialog, [&] { accept_settings(true); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() == QDialog::Accepted) {
        preferences.backend = static_cast<DesktopOcrBackend>(backend->currentIndex());
        preferences.device = static_cast<OcrExecutionProvider>(device->currentIndex());
        preferences.models = models->text().trimmed();
        preferences.config = config->text().trimmed();
        preferences.provider = provider->text().trimmed();
        preferences.language = language->currentText().trimmed();
        preferences.hotkey = shortcut->keySequence();
        preferences.translation = {static_cast<DesktopTranslationMode>(service->currentData().toInt()),
                                   listen_port->value(), existing_port->value(),
                                   server->text().trimmed(), model->text().trimmed()};
        preferences.save();
        if (check_service) {
            if (jobs_.check_translation_service(preferences.translation)) {
                tray_.showMessage(tr("正在检查翻译服务"), tr("服务就绪后会收到提示。"));
            } else {
                tray_.showMessage(tr("正在处理"), tr("当前任务结束后可以启动服务。"));
            }
        }
    }
}
