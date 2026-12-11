#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <stdexcept>
#include <string>

namespace gdi_plus {

inline void check(Gdiplus::Status status, const char *operation) {
    if (status != Gdiplus::Ok) {
        throw std::runtime_error(std::string(operation) + " (GDI+ " + std::to_string(status) + ")");
    }
}

class Session {
public:
    Session() {
        Gdiplus::GdiplusStartupInput options;
        check(Gdiplus::GdiplusStartup(&token_, &options, nullptr), "cannot initialize GDI+");
    }
    ~Session() { Gdiplus::GdiplusShutdown(token_); }
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

private:
    ULONG_PTR token_ = 0;
};

} // namespace gdi_plus
