#pragma once

#include <QString>

struct DesktopSettings;
enum class DesktopTask;

struct TaskAvailability {
    QString ocr;
    QString translation;

    QString reason(DesktopTask task) const;
};

TaskAvailability check_task_availability(const DesktopSettings &settings);
QString translation_configuration_error(const DesktopSettings &settings);
