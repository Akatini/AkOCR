#include "desktop_settings_dialog.h"

#include "desktop_jobs.h"
#include "desktop_theme.h"
#include "desktop_toolbar.h"
#include "task_availability.h"
#include "translation_service.h"
#include "window_pin_button.h"
#include "yaml_editor_dialog.h"
#include "config/translation_yaml_store.h"
#include "config/yaml_config_store.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QStackedWidget>
#include <QToolTip>
#include <QVBoxLayout>

#include <functional>
#include <stdexcept>
#include <utility>

class CaptureShortcutEdit final : public QLineEdit {
public:
    CaptureShortcutEdit(const CaptureShortcut &shortcut, std::function<void(bool)> recording_changed,
                        const QString &object_name = QStringLiteral("captureShortcut"))
        : shortcut_(shortcut), recording_changed_(std::move(recording_changed)) {
        setObjectName(object_name);
        setReadOnly(true);
        setText(shortcut_.display_text());
    }

    CaptureShortcut shortcut() const { return shortcut_; }

private:
    static Qt::Key pressed_key(const QKeyEvent &event) {
        const auto native = static_cast<Qt::Key>(event.nativeVirtualKey());
        return CaptureShortcut::is_letter_or_digit(native) ? native : static_cast<Qt::Key>(event.key());
    }

    bool event(QEvent *event) override {
        if (event->type() == QEvent::ToolTip && !isEnabled() && !toolTip().isEmpty()) {
            const auto *help = static_cast<QHelpEvent *>(event);
            QToolTip::showText(help->globalPos(), toolTip(), this);
            return true;
        }
        if (event->type() == QEvent::ShortcutOverride) {
            const auto key = pressed_key(*static_cast<QKeyEvent *>(event));
            if (CaptureShortcut::is_letter_or_digit(key) || (key >= Qt::Key_F1 && key <= Qt::Key_F12)) {
                event->accept();
                return true;
            }
        }
        return QLineEdit::event(event);
    }

    void keyPressEvent(QKeyEvent *event) override {
        const auto key = pressed_key(*event);
        const CaptureShortcut pressed{QKeyCombination(event->modifiers(), key)};
        if (!pressed.is_valid()) {
            QLineEdit::keyPressEvent(event);
            return;
        }
        event->accept();
        if (event->isAutoRepeat()) {
            return;
        }
        if (first_held_ == Qt::Key_unknown && second_held_ == Qt::Key_unknown) {
            shortcut_ = pressed;
            first_held_ = key;
        } else if (first_held_ != Qt::Key_unknown && !shortcut_.has_second_key() && key != first_held_ &&
                   pressed.first.keyboardModifiers() == shortcut_.first.keyboardModifiers()) {
            const CaptureShortcut chord{shortcut_.first, key};
            if (chord.is_valid()) {
                shortcut_ = chord;
                second_held_ = key;
            }
        }
        setText(shortcut_.display_text());
    }

    void keyReleaseEvent(QKeyEvent *event) override {
        if (!event->isAutoRepeat()) {
            const auto key = pressed_key(*event);
            if (key == first_held_) first_held_ = Qt::Key_unknown;
            if (key == second_held_) second_held_ = Qt::Key_unknown;
        }
        QLineEdit::keyReleaseEvent(event);
    }

    void focusOutEvent(QFocusEvent *event) override {
        first_held_ = Qt::Key_unknown;
        second_held_ = Qt::Key_unknown;
        QLineEdit::focusOutEvent(event);
        recording_changed_(false);
    }

    void focusInEvent(QFocusEvent *event) override {
        QLineEdit::focusInEvent(event);
        recording_changed_(true);
    }

    CaptureShortcut shortcut_;
    std::function<void(bool)> recording_changed_;
    Qt::Key first_held_ = Qt::Key_unknown;
    Qt::Key second_held_ = Qt::Key_unknown;
};

namespace {

OcrProviderKind provider_kind(DesktopOcrBackend backend) {
    return backend == DesktopOcrBackend::multimodal || backend == DesktopOcrBackend::multimodal_with_detector
        ? OcrProviderKind::multimodal : OcrProviderKind::ocr_service;
}

class SettingsPage final : public QScrollArea {
public:
    SettingsPage() {
        setObjectName("settingsPage");
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *content = new QWidget;
        content->setObjectName("settingsPageContents");
        content->setAttribute(Qt::WA_StyledBackground);
        sections_ = new QVBoxLayout(content);
        sections_->setContentsMargins(18, 16, 18, 16);
        sections_->setSpacing(12);
        sections_->addStretch();
        setWidget(content);
    }

    QFormLayout *add_section(const QString &title) {
        auto *card = new QWidget(widget());
        card->setProperty("settingsCard", true);
        card->setAttribute(Qt::WA_StyledBackground);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(14, 12, 14, 14);
        layout->setSpacing(8);
        auto *heading = new QLabel(title, card);
        heading->setProperty("settingsSectionTitle", true);
        layout->addWidget(heading);

        auto *form = new QFormLayout;
        form->setHorizontalSpacing(14);
        form->setVerticalSpacing(8);
        form->setLabelAlignment(Qt::AlignLeft);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        layout->addLayout(form);
        sections_->insertWidget(sections_->count() - 1, card);
        return form;
    }

private:
    QVBoxLayout *sections_;
};

struct PathField {
    QWidget *row;
    QLineEdit *edit;
};

PathField add_path(QFormLayout &form, const QString &label, const QString &value, const QString &filter = {}) {
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto *edit = new QLineEdit(value, row);
    edit->setPlaceholderText(QObject::tr("未选择文件"));
    edit->setToolTip(value);
    QObject::connect(edit, &QLineEdit::textChanged, edit, &QWidget::setToolTip);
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

DesktopSettingsDialog::DesktopSettingsDialog(const DesktopSettings &preferences, DesktopJobs &jobs, bool launch_at_login)
    : jobs_(jobs), config_directory_(preferences.config), client_(new QNetworkAccessManager(this)) {
    setWindowTitle(tr("AkOCR 设置"));
    setObjectName("settingsWindow");
    resize(760, 500);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    new WindowPinButton(*this);

    auto *body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    navigation_ = new QListWidget(this);
    navigation_->setObjectName("settingsNavigation");
    navigation_->setAccessibleName(tr("设置分类"));
    navigation_->setFixedWidth(144);
    navigation_->setIconSize(QSize(17, 17));
    navigation_->setSpacing(2);
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->addWidget(navigation_);

    pages_ = new QStackedWidget(this);
    pages_->setObjectName("settingsPages");
    body->addWidget(pages_, 1);
    layout->addLayout(body, 1);
    connect(navigation_, &QListWidget::currentRowChanged, pages_, &QStackedWidget::setCurrentIndex);
    const auto add_page = [this](const QString &label, ToolbarIcon icon) {
        auto *page = new SettingsPage;
        page->setAccessibleName(label);
        pages_->addWidget(page);
        auto *item = new QListWidgetItem(label, navigation_);
        item->setData(Qt::UserRole, static_cast<int>(icon));
        item->setSizeHint(QSize(0, 38));
        return page;
    };

    auto *ocr_page = add_page(tr("文字识别"), ToolbarIcon::recognize);
    auto *ocr_provider = ocr_page->add_section(tr("识别引擎"));
    auto *ocr_models = ocr_page->add_section(tr("模型文件"));
    auto *ocr_result = ocr_page->add_section(tr("识别结果"));
    setup_ocr_page(*ocr_provider, *ocr_models, *ocr_result, preferences);

    auto *translation_page = add_page(tr("翻译"), ToolbarIcon::translate);
    auto *translate = translation_page->add_section(tr("翻译选项"));
    auto *service = translation_page->add_section(tr("服务配置"));
    language_ = new QComboBox;
    language_->setObjectName("translationLanguage");
    language_->addItems({tr("简体中文"), tr("繁體中文"), tr("英语"), tr("日语"), tr("韩语"), tr("法语"), tr("德语")});
    language_->setCurrentIndex(qMax(0, language_->findText(preferences.language.trimmed())));
    translate->addRow(tr("目标语言"), language_);
    translation_backend_ = new QComboBox;
    translation_backend_->setObjectName("translationService");
    translation_backend_->addItem(tr("本地模型"), static_cast<int>(DesktopTranslationBackend::local));
    translation_backend_->addItem(tr("大模型"), static_cast<int>(DesktopTranslationBackend::language_model));
    translation_backend_->setCurrentIndex(translation_backend_->findData(static_cast<int>(preferences.translation.backend)));
    translate->addRow(tr("翻译服务"), translation_backend_);
    translation_batch_mode_ = new QComboBox;
    translation_batch_mode_->setObjectName("translationBatchMode");
    translation_batch_mode_->addItem(tr("自动"), static_cast<int>(TranslationBatchMode::automatic));
    translation_batch_mode_->addItem(tr("分组"), static_cast<int>(TranslationBatchMode::grouped));
    translation_batch_mode_->addItem(tr("逐块"), static_cast<int>(TranslationBatchMode::sequential));
    translation_batch_mode_->setCurrentIndex(qMax(0,
        translation_batch_mode_->findData(static_cast<int>(preferences.translation.batch_mode))));
    translation_batch_mode_->setToolTip(tr("适用于整图译文和译图。自动模式下，大模型优先分组，本地模型逐块翻译。"));
    translate->addRow(tr("翻译方式"), translation_batch_mode_);
    const auto model = add_path(*service, tr("翻译模型"), preferences.translation.model, tr("GGUF 模型 (*.gguf)"));
    model_ = model.edit;

    auto *port_row = new QWidget;
    auto *port_layout = new QHBoxLayout(port_row);
    port_layout->setContentsMargins(0, 0, 0, 0);
    auto *port_label = new QLabel(tr("监听端口"));
    listen_port_ = new QSpinBox;
    listen_port_->setRange(1, 65535);
    listen_port_->setValue(preferences.translation.listen_port);
    listen_port_->setKeyboardTracking(false);
    port_label->setBuddy(listen_port_);
    port_layout->addWidget(listen_port_);
    port_layout->addSpacing(8);
    status_dot_ = new QLabel;
    status_dot_->setFixedSize(8, 8);
    status_text_ = new QLabel;
    status_text_->setObjectName("translationServiceStatus");
    port_layout->addWidget(status_dot_);
    port_layout->addWidget(status_text_);
    port_layout->addStretch(1);
    service->addRow(port_label, port_row);

    start_ = new QPushButton(tr("保存并启动"));
    start_->setAutoDefault(false);
    auto *actions = new QWidget;
    auto *action_row = new QHBoxLayout(actions);
    action_row->setContentsMargins(0, 0, 0, 0);
    action_row->addWidget(start_);
    action_row->addStretch(1);
    service->addRow(QString{}, actions);
    service_message_ = new QLabel;
    service_message_->setTextFormat(Qt::PlainText);
    service_message_->setWordWrap(true);
    service_message_->setProperty("settingsHint", true);
    service->addRow(service_message_);

    translation_protocol_ = new QComboBox;
    translation_protocol_->setObjectName("translationProtocol");
    translation_protocol_->addItem(tr("OpenAI 兼容"), QStringLiteral("openai"));
    translation_protocol_->addItem(tr("Anthropic 兼容"), QStringLiteral("anthropic"));
    translation_protocol_->setCurrentIndex(preferences.translation.protocol == "anthropic" ? 1 : 0);
    service->addRow(tr("接口协议"), translation_protocol_);
    auto *edit_translation_provider = new QPushButton(tr("编辑 YAML…"));
    auto *edit_translation_credentials = new QPushButton(tr("编辑密钥…"));
    edit_translation_provider->setObjectName("editTranslationProvider");
    edit_translation_credentials->setObjectName("editTranslationCredentials");
    service->addRow(tr("接口配置"), edit_translation_provider);
    service->addRow(tr("API 密钥"), edit_translation_credentials);
    translation_config_status_ = new QLabel;
    translation_config_status_->setObjectName("translationConfigStatus");
    translation_config_status_->setTextFormat(Qt::PlainText);
    translation_config_status_->setWordWrap(true);
    translation_config_status_->setProperty("settingsHint", true);
    service->addRow(translation_config_status_);
    const auto update_translation_rows = [this, service, model_row = model.row, port_row, actions,
                                          edit_translation_provider, edit_translation_credentials] {
        const bool local = translation().backend == DesktopTranslationBackend::local;
        for (auto *row : {model_row, port_row, actions}) {
            service->setRowVisible(row, local);
        }
        service->setRowVisible(service_message_, local && !service_message_->text().isEmpty());
        service->setRowVisible(translation_protocol_, !local);
        for (auto *row : {static_cast<QWidget *>(edit_translation_provider),
                          static_cast<QWidget *>(edit_translation_credentials), static_cast<QWidget *>(translation_config_status_)}) {
            service->setRowVisible(row, !local);
        }
        if (local) {
            queue_probe();
        } else {
            probe_timer_.stop();
            ++probe_generation_;
            update_translation_status();
        }
    };
    connect(translation_backend_, &QComboBox::currentIndexChanged, this, update_translation_rows);
    connect(translation_protocol_, &QComboBox::currentIndexChanged, this, update_translation_rows);
    connect(edit_translation_provider, &QPushButton::clicked, this, [this] {
        edit_translation_yaml(TranslationYamlPart::provider);
    });
    connect(edit_translation_credentials, &QPushButton::clicked, this, [this] {
        edit_translation_yaml(TranslationYamlPart::credentials);
    });

    auto *capture_page = add_page(tr("截图"), ToolbarIcon::image);
    capture_page_ = capture_page;
    auto *capture = capture_page->add_section(tr("截屏"));
    hotkey_ = new CaptureShortcutEdit(preferences.hotkey, [this](bool recording) {
        emit hotkey_recording_changed(recording);
    });
    capture->addRow(tr("快捷键"), hotkey_);
    auto *hotkey_hint = new QLabel(tr("点击输入框后同时按下组合键，例如 Ctrl+Alt+A 或 Ctrl+A+B。"));
    hotkey_hint->setWordWrap(true);
    hotkey_hint->setProperty("settingsHint", true);
    capture->addRow(QString{}, hotkey_hint);
    capture_color_format_ = new QComboBox;
    capture_color_format_->setObjectName("captureColorFormat");
    capture_color_format_->addItem(QStringLiteral("RGB"), static_cast<int>(CaptureColorFormat::rgb));
    capture_color_format_->addItem(QStringLiteral("HSV"), static_cast<int>(CaptureColorFormat::hsv));
    capture_color_format_->setCurrentIndex(capture_color_format_->findData(static_cast<int>(preferences.capture_color_format)));
    capture->addRow(tr("取色格式"), capture_color_format_);
    pin_image_glow_ = new QCheckBox(tr("显示淡蓝光边"));
    pin_image_glow_->setObjectName("pinImageGlow");
    pin_image_glow_->setChecked(preferences.pin_image_glow);
    capture_page->add_section(tr("悬浮贴图"))->addRow(pin_image_glow_);

    auto *global_page = add_page(tr("全局设置"), ToolbarIcon::settings);
    global_page_ = global_page;
    auto *global = global_page->add_section(tr("外观与启动"));
    color_scheme_ = new QComboBox;
    color_scheme_->setObjectName("desktopColorScheme");
    color_scheme_->addItem(tr("随系统"), static_cast<int>(Qt::ColorScheme::Unknown));
    color_scheme_->addItem(tr("亮色"), static_cast<int>(Qt::ColorScheme::Light));
    color_scheme_->addItem(tr("暗色"), static_cast<int>(Qt::ColorScheme::Dark));
    color_scheme_->setCurrentIndex(color_scheme_->findData(static_cast<int>(preferences.color_scheme)));
    global->addRow(tr("界面主题"), color_scheme_);
    connect(color_scheme_, &QComboBox::currentIndexChanged, this, [this] {
        emit theme_preview_requested(color_scheme());
    });
    launch_at_login_ = new QCheckBox(tr("登录 Windows 时启动 AkOCR"));
    launch_at_login_->setObjectName("launchAtLogin");
    launch_at_login_->setChecked(launch_at_login);
    global->addRow(tr("开机自启"), launch_at_login_);
    auto *magnifier = global_page->add_section(tr("放大镜"));
    magnifier_enabled_ = new QCheckBox(tr("放大镜功能"));
    magnifier_enabled_->setObjectName("magnifierEnabled");
    magnifier_enabled_->setChecked(preferences.magnifier_enabled);
    magnifier->addRow(magnifier_enabled_);
    magnifier_mode_ = new QComboBox;
    magnifier_mode_->setObjectName("magnifierMode");
    magnifier_mode_->addItem(tr("切换放大"), static_cast<int>(MagnifierMode::toggle));
    magnifier_mode_->addItem(tr("按住放大"), static_cast<int>(MagnifierMode::hold));
    magnifier_mode_->setCurrentIndex(qMax(0, magnifier_mode_->findData(static_cast<int>(preferences.magnifier_mode))));
    magnifier->addRow(tr("触发方式"), magnifier_mode_);
    magnifier_hotkey_ = new CaptureShortcutEdit(preferences.magnifier_hotkey, [this](bool recording) {
        emit hotkey_recording_changed(recording);
    }, QStringLiteral("magnifierShortcut"));
    magnifier->addRow(tr("快捷键"), magnifier_hotkey_);
    auto *magnifier_hint = new QLabel;
    magnifier_hint->setWordWrap(true);
    magnifier_hint->setProperty("settingsHint", true);
    magnifier->addRow(QString{}, magnifier_hint);
    auto *magnifier_label = qobject_cast<QLabel *>(magnifier->labelForField(magnifier_hotkey_));
    auto *magnifier_mode_label = qobject_cast<QLabel *>(magnifier->labelForField(magnifier_mode_));
    const auto update_magnifier_controls = [this, magnifier_label, magnifier_mode_label, magnifier_hint] {
        const bool enabled = magnifier_enabled_->isChecked();
        magnifier_hotkey_->setEnabled(enabled);
        magnifier_mode_->setEnabled(enabled);
        const auto disabled_tip = tr("放大镜未开启，请先勾选上方的选项。");
        const auto shortcut_tip = enabled ? tr("点击后按下快捷键，例如 Alt+T 或 Ctrl+Shift+Z。") : disabled_tip;
        magnifier_hotkey_->setToolTip(shortcut_tip);
        if (magnifier_label) {
            magnifier_label->setToolTip(shortcut_tip);
        }
        const auto mode_tip = enabled ? tr("选择按一次切换，还是按住显示、松开隐藏。") : disabled_tip;
        magnifier_mode_->setToolTip(mode_tip);
        if (magnifier_mode_label) {
            magnifier_mode_label->setToolTip(mode_tip);
        }
        if (static_cast<MagnifierMode>(magnifier_mode_->currentData().toInt()) == MagnifierMode::hold) {
            magnifier_hint->setText(tr("按住约 %1 秒后显示鼠标附近的放大镜，松开后隐藏。")
                                        .arg(magnifier_hold_delay_ms / 1000.0, 0, 'f', 2));
        } else {
            magnifier_hint->setText(tr("按一次快捷键显示鼠标附近的放大镜，再按一次隐藏。"));
        }
    };
    connect(magnifier_enabled_, &QCheckBox::toggled, this, update_magnifier_controls);
    connect(magnifier_mode_, &QComboBox::currentIndexChanged, this, update_magnifier_controls);
    update_magnifier_controls();

    auto *footer = new QWidget(this);
    footer->setObjectName("settingsFooter");
    footer->setAttribute(Qt::WA_StyledBackground);
    auto *footer_layout = new QHBoxLayout(footer);
    footer_layout->setContentsMargins(18, 9, 18, 9);
    save_feedback_ = new QLabel(footer);
    save_feedback_->setObjectName("settingsSaveFeedback");
    save_feedback_->setTextFormat(Qt::PlainText);
    save_feedback_->hide();
    footer_layout->addWidget(save_feedback_);
    footer_layout->addStretch(1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, footer);
    buttons->button(QDialogButtonBox::Save)->setText(tr("保存"));
    buttons->button(QDialogButtonBox::Save)->setObjectName("settingsSave");
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    footer_layout->addWidget(buttons);
    layout->addWidget(footer);
    const auto request_save = [this](bool start) {
        if (start && model_->text().trimmed().isEmpty()) {
            set_service_message(tr("请选择 GGUF 翻译模型。"));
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
    save_feedback_timer_.setSingleShot(true);
    connect(&save_feedback_timer_, &QTimer::timeout, this, [this] {
        save_feedback_->clear();
        save_feedback_->hide();
    });
    connect(listen_port_, &QSpinBox::valueChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(model_, &QLineEdit::textChanged, this, &DesktopSettingsDialog::queue_probe);
    connect(&jobs_, &DesktopJobs::translation_service_checked, this, [this](quint16, const QString &error) {
        if (starting_) {
            starting_ = false;
            start_->setEnabled(true);
            queue_probe();
            set_service_message(error);
        }
    });
    update_translation_rows();
    for (auto *form : pages_->findChildren<QFormLayout *>()) {
        for (int row = 0; row < form->rowCount(); ++row) {
            auto *item = form->itemAt(row, QFormLayout::LabelRole);
            if (auto *label = item ? qobject_cast<QLabel *>(item->widget()) : nullptr) {
                label->setMinimumWidth(104);
            }
        }
    }
    navigation_->setCurrentRow(0);
    update_appearance();
    // Refresh style caches after Qt finishes changing the system palette.
    connect(&DesktopTheme::instance(), &DesktopTheme::changed, this, &DesktopSettingsDialog::update_appearance,
            Qt::QueuedConnection);
}

void DesktopSettingsDialog::update_appearance() {
    const bool dark = DesktopTheme::instance().uses_dark_colors(*this);
    const auto text = dark ? "#e7ebf6" : "#26334e";
    const auto muted = dark ? "#aebbd3" : "#566582";
    const auto disabled = dark ? "#858fac" : "#7b849a";
    const auto accent = dark ? "#c4cdff" : "#4254b2";
    const auto primary = dark ? "#abb7ff" : "#4d5fc3";
    const auto primary_text = dark ? "#1d285d" : "#ffffff";
    setStyleSheet({});
    setStyleSheet(QStringLiteral(
        "#settingsWindow, #settingsPageContents { background: %1; }"
        "#settingsNavigation { color: %5; background: %2; border: 0; border-right: 1px solid %4;"
        " padding: 13px 9px; outline: 0; }"
        "#settingsNavigation::item { color: %6; border: 1px solid transparent; border-radius: 6px; padding: 0 9px; }"
        "#settingsNavigation::item:hover { background: %8; }"
        "#settingsNavigation::item:selected { background: %9; color: %10; }"
        "#settingsPage { border: 0; }"
        "#settingsPages QWidget[settingsCard=true] { background: %3; border: 1px solid %4; border-radius: 8px; }"
        "#settingsPages QLabel, #settingsPages QCheckBox { color: %5; }"
        "#settingsPages QLabel[settingsSectionTitle=true] { color: %5; font-size: 15px; font-weight: 600; }"
        "#settingsPages QLabel[settingsHint=true] { color: %6; }"
        "#settingsPages QLineEdit { color: %5; background: %7; border: 1px solid %4;"
        " border-radius: 5px; min-height: 27px; padding-left: 7px; }"
        "#settingsPages QComboBox, #settingsPages QSpinBox { min-height: 29px; }"
        "#settingsPages QPushButton, #settingsFooter QPushButton { color: %5; background: %7; border: 1px solid %4;"
        " border-radius: 5px; min-height: 29px; padding: 0 11px; }"
        "#settingsPages QPushButton:hover, #settingsFooter QPushButton:hover { background: %8; }"
        "#settingsPages QPushButton:disabled { color: %13; background: %2; }"
        "#settingsPages QLineEdit:focus, #settingsPages QPushButton:focus,"
        " #settingsFooter QPushButton:focus, #settingsNavigation::item:focus { border-color: %14; }"
        "#settingsFooter { background: %3; border-top: 1px solid %4; }"
        "#settingsFooter QPushButton { min-width: 56px; }"
        "#settingsFooter #settingsSave { background: %11; color: %12; border-color: %11; font-weight: 600; }"
        "#settingsFooter #settingsSave:hover, #settingsFooter #settingsSave:focus { border-color: %14; }"
    ).arg(dark ? "#1b2232" : "#f7f8fc", dark ? "#222b3e" : "#f0f3f9", dark ? "#222b3e" : "#fcfcff",
          dark ? "#3d4961" : "#d9e1ee", text, muted, dark ? "#1b2232" : "#ffffff", dark ? "#2e3951" : "#eef2fb",
          dark ? "#343f6c" : "#e8ecff", accent, primary, primary_text, disabled, dark ? "#91a1ff" : "#6576e5"));
    QPalette toggle_palette;
    toggle_palette.setColor(QPalette::Highlight, QColor(primary));
    toggle_palette.setColor(QPalette::HighlightedText, QColor(primary_text));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    toggle_palette.setColor(QPalette::Accent, QColor(primary));
#endif
    for (auto *toggle : pages_->findChildren<QCheckBox *>()) {
        toggle->setPalette(toggle_palette);
    }
    save_feedback_->setStyleSheet(QStringLiteral("color: %1;").arg(accent));
    for (int row = 0; row < navigation_->count(); ++row) {
        auto *item = navigation_->item(row);
        const auto icon = static_cast<ToolbarIcon>(item->data(Qt::UserRole).toInt());
        item->setIcon(desktop_toolbar_icon(icon, QColor(muted), QColor(disabled), QColor(accent)));
    }
}

void DesktopSettingsDialog::setup_ocr_page(QFormLayout &form, QFormLayout &models, QFormLayout &result,
                                           const DesktopSettings &preferences) {
    backend_ = new QComboBox;
    backend_->setObjectName("ocrSource");
    backend_->addItems({tr("本地 OCR"), tr("云服务")});
    backend_->setCurrentIndex(preferences.backend == DesktopOcrBackend::local ? 0 : 1);
    backend_->setToolTip(tr("云服务会将待识别的图片发送给所选供应商。"));
    form.addRow(tr("识别来源"), backend_);
    device_ = new QComboBox;
    device_->addItems({tr("CPU"), tr("GPU（DirectML）"), tr("自动")});
    device_->setCurrentIndex(static_cast<int>(preferences.device));
    form.addRow(tr("推理设备"), device_);

    cloud_type_ = new QComboBox;
    cloud_type_->setObjectName("ocrCloudType");
    cloud_type_->addItem(tr("OCR 云服务商"), static_cast<int>(OcrProviderKind::ocr_service));
    cloud_type_->addItem(tr("多模态大模型"), static_cast<int>(OcrProviderKind::multimodal));
    cloud_type_->setCurrentIndex(cloud_type_->findData(static_cast<int>(provider_kind(preferences.backend))));
    form.addRow(tr("服务类型"), cloud_type_);

    provider_ = new QComboBox;
    provider_->setObjectName("ocrProvider");
    provider_->setPlaceholderText(tr("选择供应商"));
    form.addRow(tr("供应商"), provider_);
    edit_provider_ = new QPushButton(tr("编辑 YAML…"));
    edit_credentials_ = new QPushButton(tr("编辑密钥…"));
    edit_provider_->setObjectName("editOcrProvider");
    edit_credentials_->setObjectName("editOcrCredentials");
    form.addRow(tr("供应商配置"), edit_provider_);
    form.addRow(tr("API 密钥"), edit_credentials_);
    local_detection_ = new QCheckBox(tr("识别和纯文本翻译也使用本地检测"));
    local_detection_->setToolTip(tr("译图会优先使用已选的检测模型定位文字。"));
    local_detection_->setObjectName("ocrLocalDetection");
    local_detection_->setChecked(preferences.backend == DesktopOcrBackend::multimodal_with_detector);
    form.addRow(tr("文字定位"), local_detection_);

    const auto detector = add_path(models, tr("检测模型（DET）"), preferences.detector, tr("ONNX 模型 (*.onnx)"));
    const auto recognizer = add_path(models, tr("识别模型（REC）"), preferences.recognizer, tr("ONNX 模型 (*.onnx)"));
    const auto dictionary = add_path(models, tr("识别字典"), preferences.dictionary, tr("文本文件 (*.txt);;所有文件 (*)"));
    detector_ = detector.edit;
    recognizer_ = recognizer.edit;
    dictionary_ = dictionary.edit;
    detector_->setObjectName("ocrDetector");
    recognizer_->setObjectName("ocrRecognizer");
    dictionary_->setObjectName("ocrDictionary");

    provider_status_ = new QLabel;
    provider_status_->setTextFormat(Qt::PlainText);
    provider_status_->setWordWrap(true);
    provider_status_->setProperty("settingsHint", true);
    form.addRow(provider_status_);
    auto *model_status = new QLabel;
    model_status->setWordWrap(true);
    model_status->setProperty("settingsHint", true);
    models.addRow(model_status);

    auto_translate_selection_ = new QCheckBox(tr("划选文字后自动翻译"));
    auto_translate_selection_->setObjectName("ocrAutoTranslateSelection");
    auto_translate_selection_->setChecked(preferences.auto_translate_selection);
    result.addRow(auto_translate_selection_);

    const auto update_rows = [this, &form, &models, detector, recognizer, dictionary, model_status] {
        const bool local = backend_->currentIndex() == 0;
        const bool cloud_model = !local && cloud_kind() == OcrProviderKind::multimodal;
        const bool uses_detector = local || (cloud_model && local_detection_->isChecked());
        static_cast<QLabel *>(form.labelForField(provider_))->setText(cloud_model ? tr("接口协议") : tr("供应商"));
        static_cast<QLabel *>(form.labelForField(edit_provider_))->setText(cloud_model ? tr("接口配置") : tr("供应商配置"));
        form.setRowVisible(device_, local);
        form.setRowVisible(cloud_type_, !local);
        form.setRowVisible(provider_, !local);
        form.setRowVisible(edit_provider_, !local);
        form.setRowVisible(edit_credentials_, !local);
        form.setRowVisible(local_detection_, cloud_model);
        models.parentWidget()->setVisible(local || cloud_model);
        models.setRowVisible(detector.row, local || cloud_model);
        models.setRowVisible(recognizer.row, local);
        models.setRowVisible(dictionary.row, local);
        edit_provider_->setEnabled(provider_->currentIndex() >= 0);
        edit_credentials_->setEnabled(provider_->currentIndex() >= 0);

        QStringList missing;
        if (uses_detector && !QFileInfo(detector_->text().trimmed()).isFile()) missing << tr("检测模型");
        if (local && !QFileInfo(recognizer_->text().trimmed()).isFile()) missing << tr("识别模型");
        if (local && !QFileInfo(dictionary_->text().trimmed()).isFile()) missing << tr("识别字典");
        model_status->setText(missing.isEmpty() ? QString{} : tr("缺少文件：%1").arg(missing.join(tr("、"))));
        models.setRowVisible(model_status, !missing.isEmpty());
        form.setRowVisible(provider_status_, !local && !provider_status_->text().isEmpty());
    };
    connect(backend_, &QComboBox::currentIndexChanged, this, [this, update_rows](int index) {
        if (index == 1) {
            refresh_providers(provider_->currentData().toString());
        }
        update_rows();
    });
    connect(cloud_type_, &QComboBox::currentIndexChanged, this, [this, update_rows] {
        refresh_providers({});
        update_rows();
    });
    connect(provider_, &QComboBox::currentIndexChanged, this, [this, update_rows](int index) {
        if (index >= 0) {
            provider_status_->clear();
        }
        update_rows();
    });
    connect(local_detection_, &QCheckBox::toggled, this, update_rows);
    for (auto *edit : {detector_, recognizer_, dictionary_}) {
        connect(edit, &QLineEdit::textChanged, this, update_rows);
    }
    connect(edit_provider_, &QPushButton::clicked, this, [this, update_rows] {
        edit_cloud_yaml(OcrYamlPart::provider);
        update_rows();
    });
    connect(edit_credentials_, &QPushButton::clicked, this, [this] { edit_cloud_yaml(OcrYamlPart::credentials); });

    refresh_providers(preferences.backend == DesktopOcrBackend::local ? QString{} : preferences.provider);
    update_rows();
}

OcrProviderKind DesktopSettingsDialog::cloud_kind() const {
    return static_cast<OcrProviderKind>(cloud_type_->currentData().toInt());
}

void DesktopSettingsDialog::refresh_providers(const QString &selected) {
    const QSignalBlocker blocked(provider_);
    provider_->clear();
    if (cloud_kind() == OcrProviderKind::multimodal) {
        provider_->addItem(tr("OpenAI 兼容"), QStringLiteral("openai"));
        provider_->addItem(tr("Anthropic 兼容"), QStringLiteral("anthropic"));
        provider_->setCurrentIndex(selected == "anthropic" ? 1 : 0);
        provider_status_->clear();
        return;
    }
    try {
        const auto config = load_ocr_providers_config(std::filesystem::path(config_directory_.toStdWString()));
        int selection = -1;
        const auto add_providers = [&](const auto &providers) {
            for (const auto &[name, entry] : providers) {
                const auto id = QString::fromStdString(name);
                const auto label = entry.display_name.empty() ? id : QString::fromStdString(entry.display_name);
                const auto index = provider_->count();
                provider_->addItem(label, id);
                if (id == selected) {
                    selection = index;
                }
            }
        };
        add_providers(config.ocr_services);
        provider_->setCurrentIndex(selection >= 0 ? selection : (selected.isEmpty() && provider_->count() > 0 ? 0 : -1));
        if (provider_->count() == 0) {
            provider_status_->setText(tr("配置目录中没有此类型的服务。"));
        } else if (provider_->currentIndex() < 0) {
            provider_status_->setText(tr("请选择供应商。"));
        } else {
            provider_status_->clear();
        }
    } catch (const std::exception &error) {
        provider_status_->setText(tr("无法加载供应商配置。%1").arg(QString::fromUtf8(error.what())));
    }
}

void DesktopSettingsDialog::edit_cloud_yaml(OcrYamlPart part) {
    const auto name = provider_->currentData().toString();
    const auto id = name.toStdString();
    const auto kind = cloud_kind();
    const OcrProviderYamlStore store(std::filesystem::path(config_directory_.toStdWString()));
    const bool provider_config = part == OcrYamlPart::provider;
    const auto title = !provider_config ? tr("API 密钥")
        : kind == OcrProviderKind::multimodal ? tr("接口配置") : tr("供应商配置");
    try {
        QString defaults;
        std::function<QString(const QString &)> reset;
        if (provider_config) {
            if (const auto yaml = store.load_default_provider(kind, id)) {
                defaults = QString::fromStdString(*yaml);
                reset = [defaults](const QString &) { return defaults; };
            }
        } else {
            reset = [&store, kind](const QString &text) {
                return QString::fromStdString(store.clear_credentials(kind, text.toStdString()));
            };
        }
        YamlEditorDialog editor(tr("%1 · %2").arg(provider_->currentText(), title),
                                tr("保存到 %1").arg(QString::fromStdWString(store.destination(part).wstring())),
                                QString::fromStdString(store.load(kind, id, part)),
                                [&](const QString &text) {
            if (provider_config && !defaults.isEmpty() && text == defaults) {
                store.reset_provider(kind, id);
            } else {
                store.save(kind, id, part, text.toStdString());
            }
        }, this, std::move(reset), provider_config ? tr("恢复随软件提供的配置，保存后生效。")
                                                   : tr("清空密钥，保存后生效。"));
        if (editor.exec() == QDialog::Accepted && provider_config) {
            refresh_providers(name);
        }
    } catch (const std::exception &error) {
        provider_status_->setText(tr("无法打开编辑器。%1").arg(QString::fromUtf8(error.what())));
        provider_status_->show();
    }
}

DesktopSettings DesktopSettingsDialog::preferences() const {
    auto backend = DesktopOcrBackend::local;
    if (backend_->currentIndex() == 1) {
        backend = cloud_kind() == OcrProviderKind::ocr_service ? DesktopOcrBackend::cloud_ocr
            : (local_detection_->isChecked() ? DesktopOcrBackend::multimodal_with_detector : DesktopOcrBackend::multimodal);
    }
    return {backend, static_cast<OcrExecutionProvider>(device_->currentIndex()),
            detector_->text().trimmed(), recognizer_->text().trimmed(), dictionary_->text().trimmed(),
            config_directory_, provider_->currentData().toString(),
            language_->currentText(), hotkey_->shortcut(), translation(), pin_image_glow_->isChecked(),
            auto_translate_selection_->isChecked(),
            static_cast<CaptureColorFormat>(capture_color_format_->currentData().toInt()), color_scheme(),
            magnifier_enabled_->isChecked(),
            static_cast<MagnifierMode>(magnifier_mode_->currentData().toInt()), magnifier_hotkey_->shortcut()};
}

Qt::ColorScheme DesktopSettingsDialog::color_scheme() const {
    return static_cast<Qt::ColorScheme>(color_scheme_->currentData().toInt());
}

DesktopTranslationSettings DesktopSettingsDialog::translation() const {
    return {listen_port_->value(), model_->text().trimmed(),
            static_cast<DesktopTranslationBackend>(translation_backend_->currentData().toInt()),
            translation_protocol_->currentData().toString(),
            static_cast<TranslationBatchMode>(translation_batch_mode_->currentData().toInt())};
}

void DesktopSettingsDialog::edit_translation_yaml(TranslationYamlPart part) {
    const auto name = translation_protocol_->currentData().toString().toStdString();
    const TranslationYamlStore store(std::filesystem::path(config_directory_.toStdWString()));
    const bool provider = part == TranslationYamlPart::provider;
    try {
        const auto defaults = provider ? QString::fromStdString(store.default_provider(name)) : QString{};
        const auto title = provider ? tr("接口配置") : tr("API 密钥");
        YamlEditorDialog editor(tr("%1 · %2").arg(translation_protocol_->currentText(), title),
                                tr("保存到 %1").arg(QString::fromStdWString(store.destination(part).wstring())),
                                QString::fromStdString(store.load(name, part)),
                                [&](const QString &text) {
            if (provider && text == defaults) {
                store.reset_provider(name);
            } else {
                store.save(name, part, text.toStdString());
            }
        }, this, [&](const QString &text) {
            return provider ? defaults : QString::fromStdString(store.clear_credentials(text.toStdString()));
        }, provider ? tr("恢复随软件提供的配置，保存后生效。") : tr("清空密钥，保存后生效。"));
        if (editor.exec() == QDialog::Accepted) {
            update_translation_status();
        }
    } catch (const std::exception &error) {
        translation_config_status_->setText(tr("无法打开编辑器。%1").arg(QString::fromUtf8(error.what())));
    }
}

void DesktopSettingsDialog::update_translation_status() {
    const auto reason = translation_configuration_error(preferences());
    translation_config_status_->setText(reason.isEmpty() ? tr("已填写翻译接口配置。") : reason);
}

void DesktopSettingsDialog::focus_hotkey() {
    navigation_->setCurrentRow(pages_->indexOf(capture_page_));
    hotkey_->setFocus();
}

void DesktopSettingsDialog::focus_magnifier_hotkey() {
    navigation_->setCurrentRow(pages_->indexOf(global_page_));
    magnifier_hotkey_->setFocus();
}

bool DesktopSettingsDialog::launch_at_login() const {
    return launch_at_login_->isChecked();
}

void DesktopSettingsDialog::focus_startup() {
    navigation_->setCurrentRow(pages_->indexOf(global_page_));
    launch_at_login_->setFocus();
}

void DesktopSettingsDialog::show_saved() {
    save_feedback_->setText(tr("已保存"));
    save_feedback_->show();
    save_feedback_timer_.start(2200);
}

void DesktopSettingsDialog::start_service() {
    if (!jobs_.check_translation_service(translation())) {
        set_service_message(tr("当前任务结束后可启动服务。"));
        return;
    }
    starting_ = true;
    start_->setEnabled(false);
    ++probe_generation_;
    probe_timer_.stop();
    set_service_message({});
    set_status(ServiceStatus::checking, tr("正在启动…"));
}

void DesktopSettingsDialog::queue_probe() {
    if (starting_ || translation().backend != DesktopTranslationBackend::local) {
        return;
    }
    ++probe_generation_;
    set_service_message({});
    set_status(ServiceStatus::checking, tr("正在检查…"));
    probe_timer_.start(150);
}

void DesktopSettingsDialog::probe_status() {
    const auto options = translation();
    const auto alias = jobs_.managed_alias_for(options);
    if (alias.isEmpty()) {
        set_status(ServiceStatus::unavailable, tr("所选模型未启动"));
        probe_timer_.start(1500);
        return;
    }
    TranslationService::probe(*client_, *this, options.listen_port, alias, [this, generation = probe_generation_](bool ready) {
        if (generation == probe_generation_) {
            set_status(ready ? ServiceStatus::ready : ServiceStatus::unavailable, ready ? tr("服务就绪") : tr("服务未就绪"));
            probe_timer_.start(1500);
        }
    });
}

void DesktopSettingsDialog::set_service_message(const QString &message) {
    service_message_->setText(message.section('\n', 0, 0));
    service_message_->setToolTip(message);
    service_message_->setVisible(!message.isEmpty() && translation().backend == DesktopTranslationBackend::local);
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
    status_text_->setToolTip(QStringLiteral("127.0.0.1:%1").arg(listen_port_->value()));
}
