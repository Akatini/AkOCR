#include "desktop_settings_dialog.h"

#include "desktop_jobs.h"
#include "translation_service.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {

QFormLayout *add_page(QTabWidget &tabs, const QString &label) {
    auto *page = new QWidget(&tabs);
    auto *form = new QFormLayout(page);
    form->setContentsMargins(18, 18, 18, 18);
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(12);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    tabs.addTab(page, label);
    return form;
}

struct PathField {
    QWidget *row;
    QLineEdit *edit;
};

PathField add_path(QFormLayout &form, const QString &label, const QString &value, const QString &filter = {}) {
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *edit = new QLineEdit(value, row);
    auto *browse = new QPushButton(QObject::tr("浏览…"), row);
    QObject::connect(browse, &QPushButton::clicked, row, [row, edit, label, filter] {
        const auto selected = filter.isEmpty() ? QFileDialog::getExistingDirectory(row, label, edit->text())
                                               : QFileDialog::getOpenFileName(row, label, edit->text(), filter);
        if (!selected.isEmpty()) {
            edit->setText(selected);
        }
    });
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    form.addRow(label, row);
    if (auto *field_label = qobject_cast<QLabel *>(form.labelForField(row))) {
        field_label->setBuddy(edit);
    }
    return {row, edit};
}

} // namespace

DesktopSettingsDialog::DesktopSettingsDialog(const DesktopSettings &preferences, DesktopJobs &jobs)
    : jobs_(jobs), client_(new QNetworkAccessManager(this)), tabs_(new QTabWidget(this)) {
    setWindowTitle(tr("ak_ocr 设置"));
    resize(570, 365);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    tabs_->setStyleSheet("QTabWidget::pane { background: palette(base); border: 1px solid palette(midlight); border-radius: 6px; }"
                         "QTabBar::tab { color: palette(window-text); padding: 7px 15px; margin: 0 4px 4px 0; }"
                         "QTabBar::tab:selected { color: #173050; background: #dceafd; border-radius: 5px; }");
    layout->addWidget(tabs_, 1);

    auto *ocr = add_page(*tabs_, tr("文字识别"));
    backend_ = new QComboBox;
    backend_->addItems({tr("本地 OCR"), tr("腾讯云 OCR"), tr("多模态 OCR"), tr("多模态 OCR + 本地检测")});
    backend_->setCurrentIndex(static_cast<int>(preferences.backend));
    backend_->setToolTip(tr("云端选项会将图片发送给所选 OCR 服务。"));
    ocr->addRow(tr("识别后端"), backend_);
    device_ = new QComboBox;
    device_->addItems({tr("CPU"), tr("GPU（DirectML）"), tr("自动")});
    device_->setCurrentIndex(static_cast<int>(preferences.device));
    ocr->addRow(tr("推理设备"), device_);
    const auto models = add_path(*ocr, tr("模型目录"), preferences.models);
    const auto config = add_path(*ocr, tr("配置目录"), preferences.config);
    models_ = models.edit;
    config_ = config.edit;
    provider_ = new QLineEdit(preferences.provider);
    provider_->setPlaceholderText(tr("留空使用默认实例"));
    ocr->addRow(tr("云服务实例"), provider_);
    const auto update_backend = [this, ocr, models, config](int index) {
        const auto backend = static_cast<DesktopOcrBackend>(index);
        const bool local = backend == DesktopOcrBackend::local;
        ocr->setRowVisible(device_, local);
        ocr->setRowVisible(models.row, local || backend == DesktopOcrBackend::multimodal_with_detector);
        ocr->setRowVisible(config.row, !local);
        ocr->setRowVisible(provider_, !local);
    };
    connect(backend_, &QComboBox::currentIndexChanged, this, update_backend);
    update_backend(backend_->currentIndex());

    auto *translate = add_page(*tabs_, tr("翻译"));
    language_ = new QComboBox;
    language_->setEditable(true);
    language_->addItems({tr("简体中文"), tr("繁體中文"), tr("英语"), tr("日语"), tr("韩语"), tr("法语"), tr("德语")});
    language_->setCurrentText(preferences.language);
    translate->addRow(tr("目标语言"), language_);
    service_ = new QComboBox;
    service_->addItems({tr("应用启动本地模型"), tr("连接已有本地服务")});
    service_->setCurrentIndex(static_cast<int>(preferences.translation.mode));
    translate->addRow(tr("翻译服务"), service_);
    const auto model = add_path(*translate, tr("翻译模型"), preferences.translation.model, tr("GGUF 模型 (*.gguf)"));
    const auto server = add_path(*translate, tr("服务程序"), preferences.translation.executable, tr("程序 (*.exe)"));
    model_ = model.edit;
    server_ = server.edit;
    server_->setPlaceholderText(tr("留空使用随应用提供的 llama-server"));

    auto *port_row = new QWidget;
    auto *port_layout = new QHBoxLayout(port_row);
    port_layout->setContentsMargins(0, 0, 0, 0);
    auto *port_label = new QLabel(tr("监听端口"));
    const auto port_field = [port_layout](int value) {
        auto *port = new QSpinBox;
        port->setRange(1, 65535);
        port->setValue(value);
        port->setKeyboardTracking(false);
        port_layout->addWidget(port);
        return port;
    };
    listen_port_ = port_field(preferences.translation.listen_port);
    existing_port_ = port_field(preferences.translation.existing_port);
    port_layout->addSpacing(8);
    status_dot_ = new QLabel;
    status_dot_->setFixedSize(8, 8);
    status_text_ = new QLabel;
    status_text_->setObjectName("translationServiceStatus");
    port_layout->addWidget(status_dot_);
    port_layout->addWidget(status_text_);
    port_layout->addStretch(1);
    translate->addRow(port_label, port_row);

    start_ = new QPushButton;
    start_->setAutoDefault(false);
    auto *action_row = new QHBoxLayout;
    action_row->addWidget(start_);
    action_row->addStretch(1);
    translate->addRow(QString{}, action_row);
    service_message_ = new QLabel;
    service_message_->setTextFormat(Qt::PlainText);
    service_message_->setWordWrap(true);
    translate->addRow(service_message_);

    auto *capture = add_page(*tabs_, tr("截图"));
    hotkey_ = new QKeySequenceEdit(preferences.hotkey);
    hotkey_->setMaximumSequenceLength(1);
    capture->addRow(tr("截屏快捷键"), hotkey_);
    pin_image_glow_ = new QCheckBox(tr("显示淡蓝光边"));
    pin_image_glow_->setChecked(preferences.pin_image_glow);
    capture->addRow(tr("悬浮贴图"), pin_image_glow_);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    layout->addWidget(buttons);
    const auto request_save = [this](bool start) {
        if (language_->currentText().trimmed().isEmpty()) {
            tabs_->setCurrentWidget(language_->parentWidget());
            language_->setFocus();
            return;
        }
        if (start && translation().mode == DesktopTranslationMode::managed && model_->text().trimmed().isEmpty()) {
            service_message_->setText(tr("请选择 GGUF 翻译模型。"));
            model_->setFocus();
            return;
        }
        emit save_requested(start);
    };
    connect(buttons, &QDialogButtonBox::accepted, this, [request_save] { request_save(false); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(start_, &QPushButton::clicked, this, [request_save] { request_save(true); });

    probe_timer_.setSingleShot(true);
    connect(&probe_timer_, &QTimer::timeout, this, &DesktopSettingsDialog::probe_status);
    const auto update_service = [this, translate, model, server, port_label] {
        const bool managed = translation().mode == DesktopTranslationMode::managed;
        translate->setRowVisible(model.row, managed);
        translate->setRowVisible(server.row, managed);
        listen_port_->setVisible(managed);
        existing_port_->setVisible(!managed);
        port_label->setText(managed ? tr("监听端口") : tr("连接端口"));
        port_label->setBuddy(managed ? listen_port_ : existing_port_);
        start_->setText(managed ? tr("保存并启动") : tr("保存并连接"));
        queue_probe();
    };
    connect(service_, &QComboBox::currentIndexChanged, this, update_service);
    connect(listen_port_, &QSpinBox::valueChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(existing_port_, &QSpinBox::valueChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(server_, &QLineEdit::textChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(model_, &QLineEdit::textChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(&jobs_, &DesktopJobs::translation_service_checked, this, [this](quint16, const QString &error) {
        if (starting_) {
            starting_ = false;
            start_->setEnabled(true);
            queue_probe();
            service_message_->setText(error.section('\n', 0, 0));
            service_message_->setToolTip(error);
        }
    });
    update_service();
}

DesktopSettings DesktopSettingsDialog::preferences() const {
    return {static_cast<DesktopOcrBackend>(backend_->currentIndex()), static_cast<OcrExecutionProvider>(device_->currentIndex()),
            models_->text().trimmed(), config_->text().trimmed(), provider_->text().trimmed(),
            language_->currentText().trimmed(), hotkey_->keySequence(), translation(), pin_image_glow_->isChecked()};
}

DesktopTranslationSettings DesktopSettingsDialog::translation() const {
    return {static_cast<DesktopTranslationMode>(service_->currentIndex()), listen_port_->value(), existing_port_->value(),
            server_->text().trimmed(), model_->text().trimmed()};
}

void DesktopSettingsDialog::focus_hotkey() {
    tabs_->setCurrentWidget(hotkey_->parentWidget());
    hotkey_->setFocus();
}

void DesktopSettingsDialog::start_service() {
    if (!jobs_.check_translation_service(translation())) {
        service_message_->setText(tr("当前任务结束后可启动或连接服务。"));
        service_message_->setToolTip({});
        return;
    }
    starting_ = true;
    start_->setEnabled(false);
    ++probe_generation_;
    probe_timer_.stop();
    service_message_->clear();
    service_message_->setToolTip({});
    set_status(ServiceStatus::checking, translation().mode == DesktopTranslationMode::managed ? tr("正在启动…") : tr("正在连接…"));
}

void DesktopSettingsDialog::queue_probe() {
    if (starting_) {
        return;
    }
    ++probe_generation_;
    service_message_->clear();
    service_message_->setToolTip({});
    set_status(ServiceStatus::checking, tr("正在检查…"));
    probe_timer_.start(150);
}

void DesktopSettingsDialog::probe_status() {
    const auto options = translation();
    const auto alias = jobs_.managed_alias_for(options);
    if (options.mode == DesktopTranslationMode::managed && alias.isEmpty()) {
        set_status(ServiceStatus::unavailable, tr("所选模型未启动"));
        probe_timer_.start(1500);
        return;
    }
    TranslationService::probe(*client_, *this, options.port(), alias, [this, generation = probe_generation_](bool ready) {
        if (generation == probe_generation_) {
            set_status(ready ? ServiceStatus::ready : ServiceStatus::unavailable, ready ? tr("服务就绪") : tr("服务未就绪"));
            probe_timer_.start(1500);
        }
    });
}

void DesktopSettingsDialog::set_status(ServiceStatus status, const QString &text) {
    const char *color = "#778393";
    if (status == ServiceStatus::ready) {
        color = "#18844f";
    } else if (status == ServiceStatus::unavailable) {
        color = "#c43e47";
    }
    status_dot_->setStyleSheet(QString("background-color: %1; border-radius: 4px;").arg(color));
    status_text_->setText(text);
    status_text_->setToolTip(QStringLiteral("127.0.0.1:%1").arg(translation().port()));
}
