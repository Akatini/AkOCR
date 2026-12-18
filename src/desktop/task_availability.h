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
