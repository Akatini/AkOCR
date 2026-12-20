#pragma once

#include <QDialog>
#include <QTimer>

#include "desktop_settings.h"

class DesktopJobs;
class CaptureShortcutEdit;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QFormLayout;
enum class OcrYamlPart;
enum class OcrProviderKind;
enum class TranslationYamlPart;

class DesktopSettingsDialog final : public QDialog {
    Q_OBJECT
public:
    DesktopSettingsDialog(const DesktopSettings &preferences, DesktopJobs &jobs, bool launch_at_login = false);
    DesktopSettings preferences() const;
    void start_service();
    void focus_hotkey();
    bool launch_at_login() const;
    void focus_startup();

signals:
    void save_requested(bool start_service);
    void theme_preview_requested(Qt::ColorScheme scheme);

private:
    enum class ServiceStatus { checking, ready, unavailable };

    void update_tab_style();
    void setup_ocr_page(QFormLayout &form, const DesktopSettings &preferences);
    OcrProviderKind cloud_kind() const;
    void refresh_providers(const QString &selected);
    void edit_cloud_yaml(OcrYamlPart part);
    void edit_translation_yaml(TranslationYamlPart part);
    void update_translation_status();
    DesktopTranslationSettings translation() const;
    Qt::ColorScheme color_scheme() const;
    void queue_probe();
    void probe_status();
    void set_status(ServiceStatus status, const QString &text);

    DesktopJobs &jobs_;
    const QString config_directory_;
    QNetworkAccessManager *client_;
    QTimer probe_timer_;
    int probe_generation_ = 0;
    bool starting_ = false;
    QTabWidget *tabs_;
    QComboBox *backend_;
    QComboBox *device_;
    QLineEdit *detector_;
    QLineEdit *recognizer_;
    QLineEdit *dictionary_;
    QComboBox *cloud_type_;
    QComboBox *provider_;
    QCheckBox *local_detection_;
    QCheckBox *auto_translate_selection_;
    QLabel *provider_status_;
    QPushButton *edit_provider_;
    QPushButton *edit_credentials_;
    QComboBox *language_;
    QComboBox *translation_backend_;
    QComboBox *translation_batch_mode_;
    QComboBox *translation_protocol_;
    QSpinBox *listen_port_;
    QLineEdit *model_;
    CaptureShortcutEdit *hotkey_;
    QComboBox *capture_color_format_;
    QCheckBox *pin_image_glow_;
    QComboBox *color_scheme_;
    QCheckBox *launch_at_login_;
    QPushButton *start_;
    QLabel *status_dot_;
    QLabel *status_text_;
    QLabel *service_message_;
    QLabel *translation_config_status_;
};
