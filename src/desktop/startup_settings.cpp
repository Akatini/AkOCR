#include "startup_settings.h"

#include <QtCore/qt_windows.h>
#include <QCoreApplication>
#include <QDir>

namespace startup_settings {
namespace {

constexpr auto run_key = LR"(Software\Microsoft\Windows\CurrentVersion\Run)";
constexpr auto value_name = L"AkOCR";

} // namespace

bool enabled() {
    DWORD size = 0;
    return RegGetValueW(HKEY_CURRENT_USER, run_key, value_name, RRF_RT_REG_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS
        && size > sizeof(wchar_t);
}

bool set_enabled(bool enabled) {
    if (!enabled) {
        const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, run_key, value_name);
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    }
    const auto executable = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    if (executable.isEmpty()) {
        return false;
    }
    const auto command = QStringLiteral("\"%1\"").arg(executable).toStdWString();
    const auto bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    return RegSetKeyValueW(HKEY_CURRENT_USER, run_key, value_name, REG_SZ, command.c_str(), bytes) == ERROR_SUCCESS;
}

} // namespace startup_settings
