#pragma once

#include <QDialog>
#include <QTimer>

#include "desktop_settings.h"

class DesktopJobs;
class QCheckBox;
class QComboBox;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QPushButton;
class QSpinBox;
class QTabWidget;

class DesktopSettingsDialog final : public QDialog {
    Q_OBJECT
public:
    DesktopSettingsDialog(const DesktopSettings &preferences, DesktopJobs &jobs);
    DesktopSettings preferences() const;
    void start_service();
    void focus_hotkey();

signals:
    void save_requested(bool start_service);

private:
    enum class ServiceStatus { checking, ready, unavailable };

    DesktopTranslationSettings translation() const;
    void queue_probe();
    void probe_status();
    void set_status(ServiceStatus status, const QString &text);

    DesktopJobs &jobs_;
    QNetworkAccessManager *client_;
    QTimer probe_timer_;
    int probe_generation_ = 0;
    bool starting_ = false;
    QTabWidget *tabs_;
    QComboBox *backend_;
    QComboBox *device_;
    QLineEdit *models_;
    QLineEdit *config_;
    QLineEdit *provider_;
    QComboBox *language_;
    QComboBox *service_;
    QSpinBox *listen_port_;
    QSpinBox *existing_port_;
    QLineEdit *server_;
    QLineEdit *model_;
    QKeySequenceEdit *hotkey_;
    QCheckBox *pin_image_glow_;
    QPushButton *start_;
    QLabel *status_dot_;
    QLabel *status_text_;
    QLabel *service_message_;
};
