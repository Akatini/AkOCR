#include <QtCore/qt_windows.h>
#include <dwmapi.h>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QCursor>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QHelpEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QSpinBox>
#include <QTabBar>
#include <QSyntaxHighlighter>
#include <QStackedWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "app/ocr_translation_layout.h"
#include "capture_overlay.h"
#include "capture_panel.h"
#include "config/translation_yaml_store.h"
#include "config/yaml_config_store.h"
#include "desktop_app.h"
#include "desktop_jobs.h"
#include "desktop_magnifier.h"
#include "desktop_settings_dialog.h"
#include "desktop_theme.h"
#include "desktop_toolbar.h"
#include "image/image_text_editor.h"
#include "image/text_baseline.h"
#include "image_selection_window.h"
#include "image_windows.h"
#include "ocr/result.h"
#include "result_window.h"
#include "selection_translation.h"
#include "task_availability.h"
#include "translation_service.h"
#include "translation/engine.h"

namespace {

void expect(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_long_translation_fits() {
    constexpr int width = 160;
    constexpr int height = 96;
    RgbImage source{width, height, std::vector<unsigned char>(width * height * 3, 255)};
    const auto ink = [&](OcrRect bounds) {
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            std::fill_n(source.pixels.begin() + (y * width + bounds.left) * 3, (bounds.right - bounds.left) * 3, 32);
        }
    };
    ink({52, 34, 64, 50});
    ink({72, 34, 90, 50});
    ink({52, 76, 86, 84});
    OcrResult recognition;
    recognition.page.image_width = width;
    recognition.page.image_height = height;
    recognition.text_lines = {
        {"OK", {{"OK", OcrGeometry{{50, 30, 94, 60}, {}, OcrGeometrySource::local_detector}, {}, {}}}},
        {"Next", {{"Next", OcrGeometry{{50, 74, 90, 87}, {}, OcrGeometrySource::local_detector}, {}, {}}}}
    };
    const TextBaseline baseline{{50, 60}, {94, 60}, 0, false, {{0, 0}}};
    auto result = source;
    ImageTextEditor{}.replace_on_baselines(source, result, recognition, {baseline},
                                           "This is a significantly longer translated label.");
    const auto next_row = 74 * width * 3;
    expect(result.pixels[(34 * width + 52) * 3] == 255, "long translation left the original strokes behind");
    expect(std::any_of(result.pixels.begin(), result.pixels.begin() + next_row,
                       [](unsigned char value) { return value != 255; }), "long translation erased the text without painting");
    expect(std::equal(result.pixels.begin() + next_row, result.pixels.end(), source.pixels.begin() + next_row),
           "long translation changed the next line");
}

void test_translation_near_angled_text() {
    constexpr int width = 160;
    constexpr int height = 120;
    RgbImage source{width, height, std::vector<unsigned char>(width * height * 3, 255)};
    const auto ink = [&](OcrRect bounds) {
        for (int y = bounds.top; y < bounds.bottom; ++y) {
            std::fill_n(source.pixels.begin() + (y * width + bounds.left) * 3, (bounds.right - bounds.left) * 3, 32);
        }
    };
    ink({52, 34, 64, 50});
    ink({72, 34, 90, 50});
    ink({141, 65, 146, 69});
    const TextQuad neighbor{{{91, 103}, {145, 57}, {153, 68}, {99, 114}}};
    OcrResult recognition;
    recognition.page.image_width = width;
    recognition.page.image_height = height;
    recognition.text_lines = {
        {"OK", {{"OK", OcrGeometry{{50, 30, 94, 60}, {}, OcrGeometrySource::local_detector}, {}, {}}}},
        {"Next", {{"Next", OcrGeometry{{91, 57, 153, 114}, neighbor, OcrGeometrySource::local_detector}, {}, {}}}}
    };
    const TextBaseline baseline{{50, 60}, {94, 60}, 0, false, {{0, 0}}};
    auto result = source;
    ImageTextEditor{}.replace_on_baselines(source, result, recognition, {baseline}, "Yes");
    expect(result.pixels != source.pixels, "the nearby angled box blocked an otherwise safe replacement");
    for (int y = 57; y < height; ++y) {
        const auto first = (y * width + 115) * 3;
        const auto end = (y + 1) * width * 3;
        expect(std::equal(result.pixels.begin() + first, result.pixels.begin() + end, source.pixels.begin() + first),
               "the replacement changed nearby angled text");
    }
}

void test_translation_layout() {
    for (const int scale : {1, 2}) {
        const int width = 520 * scale;
        const int height = 210 * scale;
        const unsigned char background = scale == 1 ? 248 : 15;
        const unsigned char foreground = scale == 1 ? 31 : 226;
        RgbImage source{width, height, std::vector<unsigned char>(width * height * 3, background)};
        OcrResult recognition;
        recognition.page.image_width = width;
        recognition.page.image_height = height;
        const auto fill = [&](OcrRect box) {
            for (int y = box.top; y < box.bottom; ++y) {
                std::fill_n(source.pixels.begin() + (y * width + box.left) * 3,
                            (box.right - box.left) * 3, foreground);
            }
        };
        const auto append = [&](const char *text, int x, int y, int advance, bool marker = false,
                                bool marker_inside_box = false) {
            auto box = OcrRect{x * scale, y * scale, (x + advance) * scale, (y + 16) * scale};
            fill(box);
            if (marker) {
                const OcrRect icon{(x - 25) * scale, (y + 1) * scale, (x - 10) * scale, (y + 15) * scale};
                fill(icon);
                if (marker_inside_box) {
                    box.left = icon.left;
                }
            }
            recognition.text_lines.push_back({text, {{text, OcrGeometry{box, {}, OcrGeometrySource::local_detector},
                                                       {}, {}}}});
        };
        const auto offline = TranslationEngine::local(1, TranslationBatchMode::grouped);
        const auto blocks = [&] {
            const auto baselines = estimate_text_baselines(source, recognition);
            TranslationRequestCounts counts;
            auto result = translate_ocr_blocks(recognition, source, baselines, u8"简体中文", offline, 2048, &counts);
            expect(counts.groups == 0 && counts.single_blocks == 0, "preserved text was sent for translation");
            return result;
        };

        fill({12 * scale, 0, 20 * scale, height});
        append(u8"这是自然换行的正文，上面的几句内容", 35, 24, 240);
        append(u8"需要继续结合这一行的意思来理解，最后", 35, 89, 228);
        append(u8"在这一行结束。", 35, 154, 100);
        append(u8"1 关注者", 365, 25, 78);
        append(u8"0 派生项目", 365, 50, 84);
        const auto mixed = blocks();
        expect(mixed.size() == 3 && mixed[0].fragments.size() == 3 &&
               mixed[1].fragments.size() == 1 && mixed[2].fragments.size() == 1,
               "wrapped prose and independent counts in adjacent columns lost their boundaries");

        for (int y = 68 * scale; y < 69 * scale; ++y) {
            std::fill_n(source.pixels.begin() + (y * width + 32 * scale) * 3, 258 * scale * 3,
                        static_cast<unsigned char>(background == 248 ? 233 : 34));
        }
        const auto divided = blocks();
        expect(divided.size() == 4 && divided.front().fragments.size() == 1,
               "the horizontal divider did not preserve a paragraph boundary");

        recognition.text_lines.clear();
        std::fill(source.pixels.begin(), source.pixels.end(), background);
        fill({6 * scale, 0, 14 * scale, height});
        const std::array names{"Templates", "Guides", ".editorconfig", "build.toml", u8"归档 文档"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            append(names[i], 50, 18 + 27 * static_cast<int>(i), 95, true, i == 1);
        }
        const auto files = blocks();
        expect(files.size() == names.size(), "directory listing was merged into prose");
        for (std::size_t i = 0; i < names.size(); ++i) {
            expect(files[i].preserved && files[i].translated == names[i] && files[i].content_left &&
                   *files[i].content_left >= 40 * scale && *files[i].content_left <= 50 * scale,
                   "directory entry or its leading graphic was not preserved");
        }

        recognition.text_lines.clear();
        std::fill(source.pixels.begin(), source.pixels.end(), background);
        append("design", 50, 18, 95, true);
        append(u8"设计", 350, 18, 65, true);
        append("components", 86, 45, 100, true);
        append(u8"组件", 380, 45, 65, true);
        append("theme.json", 122, 72, 100, true);
        append(u8"文档", 380, 72, 65, true);
        append("layout.css", 122, 99, 102, true);
        append("scripts", 50, 126, 76, true);
        append("release", 86, 153, 70, true);
        fill({31 * scale, 177 * scale, 245 * scale, 201 * scale});
        // A short OCR box on a highlighted row can clip part of the icon.
        append("archive", 50, 181, 77, true);
        auto &highlighted = recognition.text_lines.back().fragments.front().geometry->bounds;
        highlighted.top += 5 * scale;
        highlighted.bottom -= 5 * scale;

        const auto tree = blocks();
        const std::array tree_names{"design", "components", "theme.json", "layout.css", "scripts", "release", "archive"};
        expect(tree.size() == tree_names.size() + 3, "an indented tree swallowed another column or merged its nodes");
        std::size_t entries = 0;
        for (const auto &node : tree) {
            if (node.preserved) {
                expect(entries < tree_names.size() && node.translated == tree_names[entries++],
                       "an indented entry changed spelling or reading order");
            }
        }
        expect(entries == tree_names.size(), "indented menu rows were confused with directory entries");

        recognition.text_lines.clear();
        std::fill(source.pixels.begin(), source.pixels.end(), background);
        append(u8"1. 核对记录", 50, 18, 130, true, true);
        append(u8"2. 确认金额", 50, 45, 130, true);
        const auto numbered = blocks();
        expect(numbered.size() == 2 && !numbered[0].content_left && !numbered[1].content_left,
               "an OCR-recognized number was mistaken for a graphic outside the text");
    }
}

void test_translation_protects_leading_graphic() {
    constexpr int width = 200;
    constexpr int height = 100;
    RgbImage source{width, height, std::vector<unsigned char>(width * height * 3, 255)};
    for (int y = 37; y < 53; ++y) {
        std::fill_n(source.pixels.begin() + (y * width + 25) * 3, 22 * 3, 32);
        std::fill_n(source.pixels.begin() + (y * width + 62) * 3, 30 * 3, 32);
    }
    OcrResult recognition;
    recognition.page.image_width = width;
    recognition.page.image_height = height;
    recognition.text_lines = {
        {"OK", {{"OK", OcrGeometry{{25, 32, 96, 57}, {}, OcrGeometrySource::local_detector}, {}, {}}}}
    };
    const TextBaseline baseline{{25, 54}, {95, 54}, 0, false, {{0, 0}}};
    auto result = source;
    ImageTextEditor{}.replace_on_baselines(source, result, recognition, {baseline}, "A longer replacement", {}, 54);
    expect(result.pixels != source.pixels, "the graphic boundary prevented replacing the text");
    for (int y = 0; y < height; ++y) {
        const auto first = y * width * 3;
        expect(std::equal(result.pixels.begin() + first, result.pixels.begin() + first + 54 * 3,
                          source.pixels.begin() + first), "replacement changed pixels left of the text boundary");
    }
}

void drag_widget(QWidget &widget, const QPoint &from, const QPoint &to) {
    const auto destination = widget.mapToGlobal(to);
    QMouseEvent press(QEvent::MouseButtonPress, from, widget.mapToGlobal(from), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, to, destination, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
    QApplication::sendEvent(&widget, &move);
    QMouseEvent release(QEvent::MouseButtonRelease, widget.mapFromGlobal(destination), destination, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &release);
}

void place_test_cursor(const QPoint &point) {
    for (int attempt = 0; attempt < 5; ++attempt) {
        SetPhysicalCursorPos(point.x(), point.y());
        QApplication::processEvents();
        POINT actual{};
        GetPhysicalCursorPos(&actual);
        if (QPoint(actual.x, actual.y) == point) {
            return;
        }
        QThread::msleep(2);
    }
    throw std::runtime_error(QString("could not move the test cursor to (%1, %2)").arg(point.x()).arg(point.y()).toStdString());
}

QPoint native_client_point(QWidget &widget, const QPoint &local) {
    RECT frame{};
    GetWindowRect(reinterpret_cast<HWND>(widget.winId()), &frame);
    const auto ratio = widget.devicePixelRatioF();
    return QPoint(frame.left + qRound(local.x() * ratio), frame.top + qRound(local.y() * ratio));
}

void drag_pin_with_cursor(QWidget &pin, const QPoint &from, const QPoint &to) {
    const auto native_from = native_client_point(pin, from);
    const auto native_to = native_from + QPoint(qRound((to.x() - from.x()) * pin.devicePixelRatioF()),
                                                qRound((to.y() - from.y()) * pin.devicePixelRatioF()));
    place_test_cursor(native_from);
    const QPointF press_global = QCursor::pos();
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(pin.mapFromGlobal(press_global)), press_global, Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&pin, &press);
    place_test_cursor(native_to);
    const QPointF move_global = QCursor::pos();
    QMouseEvent move(QEvent::MouseMove, QPointF(pin.mapFromGlobal(move_global)), move_global, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&pin, &move);
    QApplication::processEvents();
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(pin.mapFromGlobal(move_global)), move_global, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&pin, &release);
}

void send_test_key(UINT virtual_key, bool pressed) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = virtual_key;
    input.ki.dwFlags = pressed ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(INPUT));
}

QPushButton *panel_button(QWidget &panel, const QString &label) {
    for (auto *button : panel.findChildren<QPushButton *>()) {
        if (button->text() == label || button->accessibleName() == label) {
            return button;
        }
    }
    throw std::runtime_error(("toolbar action is missing: " + label).toStdString());
}

DesktopSettings task_fixture_settings(const QTemporaryDir &directory) {
    auto settings = DesktopSettings::load();
    settings.backend = DesktopOcrBackend::local;
    settings.detector = directory.filePath("invalid-detector.onnx");
    settings.recognizer = directory.filePath("recognizer.onnx");
    settings.dictionary = directory.filePath("dictionary.txt");
    settings.translation.model = directory.filePath("translation.gguf");
    for (const auto &path : {settings.detector, settings.recognizer, settings.dictionary, settings.translation.model}) {
        QFile file(path);
        // Pass the configuration check, then fail during actual ONNX model loading.
        expect(file.open(QIODevice::WriteOnly) && file.write(path == settings.translation.model ? "GGUF" : "test fixture") > 0,
               "could not write a task configuration fixture");
    }
    return settings;
}

void expect_disabled_hint(QPushButton &button, const QString &reason) {
    expect(!button.isEnabled() && button.toolTip().contains(reason), "an unavailable action did not explain its prerequisite");
    const auto point = button.rect().center();
    QHelpEvent hover(QEvent::ToolTip, point, button.mapToGlobal(point));
    QApplication::sendEvent(&button, &hover);
    const auto shows_reason = [&] { return QToolTip::isVisible() && QToolTip::text().contains(reason); };
    if (!shows_reason()) {
        QEventLoop tooltip_events;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &tooltip_events, [&] {
            if (shows_reason()) {
                tooltip_events.quit();
            }
        });
        poll.start(20);
        QTimer::singleShot(1000, &tooltip_events, &QEventLoop::quit);
        tooltip_events.exec();
    }
    expect(shows_reason(), "hovering over a disabled action did not show its reason");
    QToolTip::hideText();
}

bool cancel_save(CapturePanel &panel, QWidget &surface) {
    bool hidden_while_saving = false;
    QTimer::singleShot(0, &panel, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            hidden_while_saving = !surface.isVisible();
            dialog->reject();
        }
    });
    panel_button(panel, QStringLiteral("保存"))->click();
    return hidden_while_saving && surface.isVisible() && panel.isVisible();
}

void test_capture() {
    QImage screen(1280, 720, QImage::Format_RGB32);
    screen.setDevicePixelRatio(2);
    screen.fill(Qt::blue);
    screen.setPixelColor(240, 170, Qt::red);
    screen.setPixelColor(180, 124, Qt::green);
    screen.setPixelColor(0, 0, Qt::magenta);
    screen.setPixelColor(260, 204, Qt::yellow);
    auto *primary = QApplication::primaryScreen();
    expect(primary != nullptr, "Qt did not create a test screen");
    CaptureOverlay overlay(*primary, screen, CaptureColorFormat::rgb);
    overlay.setAttribute(Qt::WA_DeleteOnClose, false);
    overlay.resize(640, 360);
    overlay.show();
    drag_widget(overlay, {120, 85}, {249, 164});
    auto *panel = overlay.findChild<CapturePanel *>();
    expect(overlay.isVisible() && panel && panel->isVisible(), "selection closed on mouse release");
    expect(panel->image().size() == QSize(260, 160), "selection did not map from logical to physical pixels");
    expect(panel->image().pixelColor(0, 0) == QColor(Qt::red), "selection started at the wrong physical pixel");

    struct ResizeStep { QPoint from; QPoint to; QSize pixels; };
    const ResizeStep steps[] = {
        {{120, 85}, {102, 70}, {296, 190}},
        {{249, 70}, {272, 62}, {342, 206}},
        {{102, 164}, {90, 192}, {366, 262}},
        {{272, 192}, {300, 200}, {422, 278}},
        {{300, 200}, {20, 15}, {6, 6}},
        {{92, 64}, {730, 420}, {1100, 596}}
    };
    for (const auto &step : steps) {
        drag_widget(overlay, step.from, step.to);
        expect(panel->isVisible() && panel->image().size() == step.pixels, "corner drag did not update the crop");
    }
    QImage submitted;
    QObject::connect(&overlay, &CaptureOverlay::task_requested, &overlay, [&](DesktopTask task, const QImage &image) {
        if (task == DesktopTask::translate_image) {
            submitted = image;
        }
    });
    panel->update_task_availability({});
    panel_button(*panel, QStringLiteral("译图"))->click();
    expect(submitted.size() == QSize(1100, 596) && submitted.pixelColor(0, 0) == QColor(Qt::green),
           "toolbar did not submit the adjusted crop at the correct physical coordinates");
    expect(cancel_save(*panel, overlay), "cancelling save did not restore the selection overlay");

    const auto expect_crop = [&](const QRect &area) {
        auto expected = screen.copy(area);
        expected.setDevicePixelRatio(1);
        expect(panel->isVisible() && panel->image() == expected, "the toolbar did not use the current selection");
    };
    const auto hover = [&](const QPoint &point) {
        QMouseEvent event(QEvent::MouseMove, point, overlay.mapToGlobal(point), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&overlay, &event);
        return overlay.cursor().shape();
    };
    expect(hover({92, 210}) == Qt::SizeHorCursor, "the left edge did not offer horizontal resizing");
    drag_widget(overlay, {92, 210}, {112, 228});
    expect_crop(QRect(220, 124, 1060, 596));
    drag_widget(overlay, {639, 215}, {619, 185});
    expect_crop(QRect(220, 124, 1020, 596));
    expect(hover({350, 63}) == Qt::SizeVerCursor, "the top edge did not offer vertical resizing");
    drag_widget(overlay, {350, 63}, {366, 73});
    expect_crop(QRect(220, 144, 1020, 576));
    drag_widget(overlay, {310, 359}, {330, 329});
    expect_crop(QRect(220, 144, 1020, 516));

    expect(hover({300, 190}) == Qt::OpenHandCursor, "the selection interior did not offer dragging");
    drag_widget(overlay, {300, 190}, {280, 180});
    expect_crop(QRect(180, 124, 1020, 516));
    drag_widget(overlay, {300, 190}, {-200, -100});
    expect_crop(QRect(0, 0, 1020, 516));
    drag_widget(overlay, {240, 120}, {900, 500});
    expect_crop(QRect(260, 204, 1020, 516));

    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&overlay, &escape);
    expect(!overlay.isVisible(), "Escape did not dismiss the selection and toolbar");
}

void test_capture_window_selection() {
    auto *screen = QApplication::primaryScreen();
    QImage screenshot(1200, 760, QImage::Format_RGB32);
    screenshot.setDevicePixelRatio(2);
    screenshot.fill(Qt::white);
    const QRect front(81, 61, 407, 301);
    const QRect back(280, 140, 400, 300);
    const QRect partly_outside(-45, 380, 241, 255);
    screenshot.setPixelColor(front.topLeft(), Qt::red);
    const auto origin = screen->geometry().topLeft();
    CaptureOverlay overlay(*screen, screenshot, CaptureColorFormat::rgb,
                           {front.translated(origin), back.translated(origin), partly_outside.translated(origin)});
    overlay.setAttribute(Qt::WA_DeleteOnClose, false);
    overlay.resize(600, 380);
    overlay.show();

    const auto hover = [&](const QPoint &point) {
        QMouseEvent event(QEvent::MouseMove, point, overlay.mapToGlobal(point),
                         Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&overlay, &event);
    };
    const auto preview_pixel = [&](const QPoint &point) {
        const auto frame = overlay.grab();
        return frame.toImage().pixelColor(point * frame.devicePixelRatio());
    };
    const QPoint overlap(155, 105);
    hover(overlap);
    expect(preview_pixel({55, 55}) == QColor(Qt::white) && preview_pixel({315, 95}) != QColor(Qt::white),
           "hover did not highlight the front window in an overlap");
    expect(!overlay.findChild<CapturePanel *>(), "hovering committed a crop");
    hover({315, 95});
    expect(preview_pixel({315, 95}) == QColor(Qt::white) && preview_pixel({55, 55}) != QColor(Qt::white),
           "hover did not switch to the other window");
    hover({550, 350});
    expect(preview_pixel({315, 95}) != QColor(Qt::white), "hover on the desktop left a stale preview");

    drag_widget(overlay, overlap, overlap + QPoint(1, 1));
    auto *panel = overlay.findChild<CapturePanel *>();
    const auto expect_crop = [&](const QRect &area) {
        auto expected = screenshot.copy(area);
        expected.setDevicePixelRatio(1);
        expect(panel && panel->isVisible() && panel->image() == expected, "window selection cropped the wrong pixels");
    };
    expect_crop(front);
    drag_widget(overlay, overlap, overlap);
    expect_crop(front);
    drag_widget(overlay, {80, 30}, {80, 42});
    expect_crop(QRect(80, 84, 408, 278));

    overlay.clear_selection();
    drag_widget(overlay, overlap, {219, 149});
    expect_crop(QRect(310, 210, 130, 90));

    overlay.clear_selection();
    drag_widget(overlay, {45, 235}, {45, 235});
    expect_crop(partly_outside.intersected(screenshot.rect()));
    overlay.clear_selection();
    drag_widget(overlay, {550, 350}, {550, 350});
    expect(!panel->isVisible(), "clicking the desktop created a selection");
}

void test_capture_native_windows() {
    if (QApplication::platformName() != "windows") {
        return;
    }
    DesktopApp desktop;
    for (auto *screen : QApplication::screens()) {
        QWidget window(nullptr, Qt::Window | Qt::WindowStaysOnTopHint);
        window.setWindowTitle("Capture window fixture");
        window.setScreen(screen);
        window.setGeometry(QRect(screen->geometry().topLeft() + QPoint(65, 95), QSize(320, 190)));
        window.show();
        window.raise();
        QApplication::processEvents();
        DwmFlush();
        RECT frame{};
        const auto handle = reinterpret_cast<HWND>(window.winId());
        expect(SUCCEEDED(DwmGetWindowAttribute(handle, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))),
               "could not read the fixture's visible Windows frame");

        desktop.capture();
        QApplication::processEvents();
        CaptureOverlay *overlay = nullptr;
        for (auto *top_level : QApplication::topLevelWidgets()) {
            if (auto *candidate = qobject_cast<CaptureOverlay *>(top_level);
                candidate && candidate->isVisible() && candidate->screen() == screen) {
                overlay = candidate;
                break;
            }
        }
        expect(overlay, "the fixture screen did not start a capture");
        const auto position = overlay->mapFromGlobal(window.geometry().center());
        drag_widget(*overlay, position, position);
        const auto *panel = overlay->findChild<CapturePanel *>();
        const QSize expected(frame.right - frame.left, frame.bottom - frame.top);
        expect(panel && panel->image().size() == expected, "native capture did not crop to the visible window frame");
        overlay->close();
        QApplication::processEvents();
    }
}

void test_capture_color_picker() {
    auto *screen = QApplication::primaryScreen();
    expect(screen, "the color picker test needs a screen");
    QImage screenshot(800, 600, QImage::Format_RGB32);
    screenshot.setDevicePixelRatio(2);
    screenshot.fill(Qt::black);
    screenshot.setPixelColor(200, 160, QColor(0, 128, 255));

    for (const auto format : {CaptureColorFormat::rgb, CaptureColorFormat::hsv}) {
        CaptureOverlay overlay(*screen, screenshot, format);
        overlay.setAttribute(Qt::WA_DeleteOnClose, false);
        overlay.resize(400, 300);
        overlay.show();
        const auto hover = [&](const QPoint &point) {
            QMouseEvent move(QEvent::MouseMove, point, overlay.mapToGlobal(point), Qt::NoButton,
                             Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&overlay, &move);
        };
        hover({100, 80});
        auto *picker = overlay.findChild<QWidget *>("captureColorPicker");
        expect(picker && picker->isVisible() && overlay.rect().contains(picker->geometry()),
               "the pointer sample was not visible inside the capture overlay");
        auto *coordinates = picker->findChild<QLabel *>("capturePickerCoordinates");
        auto *color = picker->findChild<QLabel *>("capturePickerColor");
        const auto global = screen->geometry().topLeft() + QPoint(200, 160);
        expect(coordinates && coordinates->text() == QStringLiteral("(%1, %2)").arg(global.x()).arg(global.y()),
               "the pointer position did not use the desktop pixel coordinates");
        const auto expected = format == CaptureColorFormat::hsv ? QStringLiteral("209°, 100%, 100%")
                                                                : QStringLiteral("0, 128, 255");
        expect(color && color->text().endsWith(expected), "the sampler did not read the high DPI source pixel");
        QKeyEvent copy(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
        QApplication::sendEvent(&overlay, &copy);
        expect(QApplication::clipboard()->text() == expected, "C did not copy the selected color format");
        drag_widget(overlay, {90, 70}, {150, 120});
        hover({100, 80});
        expect(coordinates->text() == "(20, 20)" && color->text().endsWith(expected),
               "the sample was not relative to the cropped image");
        drag_widget(overlay, {120, 95}, {130, 105});
        hover({100, 80});
        expect(coordinates->text() == "(0, 0)", "moving the selection did not move the coordinate origin");
        hover({399, 299});
        expect(overlay.rect().contains(picker->geometry()), "the sampler extended past the screen edge");
    }
}

void test_capture_pointer_keys() {
    if (QApplication::platformName() != "windows") {
        return;
    }
    POINT original{};
    expect(GetPhysicalCursorPos(&original), "could not read the cursor position");
    const auto restore_cursor = qScopeGuard([original] { SetPhysicalCursorPos(original.x, original.y); });
    for (auto *screen : QApplication::screens()) {
        QImage screenshot(screen->grabWindow(0).size(), QImage::Format_RGB32);
        expect(!screenshot.isNull(), "could not determine the screen's capture dimensions");
        screenshot.fill(Qt::black);
        const auto pixel = screenshot.rect().center();
        const auto position = screen->geometry().topLeft() + pixel;
        screenshot.setPixelColor(pixel + QPoint(1, 0), QColor(20, 100, 240));

        CaptureOverlay overlay(*screen, screenshot, CaptureColorFormat::rgb);
        overlay.setAttribute(Qt::WA_DeleteOnClose, false);
        overlay.show();
        overlay.activateWindow();
        overlay.setFocus();
        expect(SetPhysicalCursorPos(position.x(), position.y()), "could not position the cursor for the capture test");
        QApplication::processEvents();

        const auto press = [&](Qt::Key key, QPoint expected, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QKeyEvent event(QEvent::KeyPress, key, modifiers);
            QApplication::sendEvent(&overlay, &event);
            POINT actual{};
            expect(GetPhysicalCursorPos(&actual) && QPoint(actual.x, actual.y) == expected,
                   "an arrow key did not move the cursor by the expected physical pixel");
        };
        press(Qt::Key_Right, position + QPoint(1, 0));
        QEventLoop refresh;
        QTimer::singleShot(40, &refresh, &QEventLoop::quit);
        refresh.exec();
        const auto *coordinates = overlay.findChild<QLabel *>("capturePickerCoordinates");
        const auto *color = overlay.findChild<QLabel *>("capturePickerColor");
        const auto expected = QStringLiteral("(%1, %2)").arg(position.x() + 1).arg(position.y());
        expect(coordinates && coordinates->isVisible() && coordinates->text() == expected &&
               color && color->text().endsWith("20, 100, 240"), "the sampler did not follow the arrow key to the adjacent pixel");
        press(Qt::Key_Down, position + QPoint(1, 1));
        press(Qt::Key_Left, position + QPoint(0, 1));
        press(Qt::Key_Up, position, Qt::KeypadModifier);
        press(Qt::Key_Right, position, Qt::ControlModifier);
    }
}

void test_capture_multiple_screens() {
    const auto screens = QApplication::screens();
    if (QApplication::platformName() != "windows" || screens.size() < 2) {
        return;
    }

    DesktopApp desktop;
    const auto visible_overlays = [] {
        QList<CaptureOverlay *> overlays;
        for (auto *window : QApplication::topLevelWidgets()) {
            if (auto *overlay = qobject_cast<CaptureOverlay *>(window); overlay && overlay->isVisible()) {
                overlays.append(overlay);
            }
        }
        return overlays;
    };
    desktop.capture();
    QApplication::processEvents();
    const auto overlays = visible_overlays();
    expect(overlays.size() == screens.size(), "one capture did not open on every display");
    desktop.capture();
    QApplication::processEvents();
    expect(visible_overlays().size() == overlays.size(), "starting capture again opened extra overlays");
    CaptureOverlay *primary = nullptr;
    CaptureOverlay *secondary = nullptr;
    for (auto *screen : screens) {
        const auto matches = [&](CaptureOverlay *overlay) { return overlay->screen() == screen; };
        const auto found = std::find_if(overlays.begin(), overlays.end(), matches);
        expect(found != overlays.end() && (*found)->geometry() == screen->geometry(),
               "an overlay did not match its display");
        if (screen == QApplication::primaryScreen()) {
            primary = *found;
        } else {
            secondary = *found;
        }
    }
    expect(primary && secondary, "capture did not have a primary and secondary overlay");
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(primary, &leave);
    const QPoint sample_point(30, 30);
    QMouseEvent move(QEvent::MouseMove, sample_point, secondary->mapToGlobal(sample_point),
                     Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(secondary, &move);
    auto *sample = secondary->findChild<QLabel *>("capturePickerColor");
    expect(sample && sample->isVisible(), "the color picker did not follow the pointer to a secondary display");
    QApplication::clipboard()->setText({});
    QKeyEvent copy_color(QEvent::KeyPress, Qt::Key_C, Qt::NoModifier);
    QApplication::sendEvent(primary, &copy_color);
    expect(QApplication::clipboard()->text() == sample->text().section("  ", 1),
           "C did not copy from the display under the pointer");
    drag_widget(*primary, {40, 40}, {179, 109});
    auto *first = primary->findChild<CapturePanel *>();
    expect(first && first->isVisible(), "the primary display did not allow selection");
    auto *previous = first;
    for (auto *overlay : overlays) {
        if (overlay != primary) {
            drag_widget(*overlay, {40, 40}, {179, 109});
            auto *panel = overlay->findChild<CapturePanel *>();
            expect(panel && panel->isVisible() && !previous->isVisible(), "selection did not switch displays");
            previous = panel;
        }
    }
    auto *second = previous;
    const auto expect_hidden = [&] { return visible_overlays().isEmpty(); };
    bool hidden_while_saving = false;
    QTimer::singleShot(0, second, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            hidden_while_saving = expect_hidden();
            dialog->reject();
        }
    });
    panel_button(*second, QStringLiteral("保存"))->click();
    expect(hidden_while_saving && visible_overlays().size() == overlays.size() && second->isVisible(),
           "cancelling save did not restore every capture overlay");
    const auto expected = second->image();
    panel_button(*second, QStringLiteral("复制"))->click();
    expect(!expected.isNull() && QApplication::clipboard()->image() == expected && expect_hidden(),
           "copying the secondary selection did not finish the capture on all screens");

    desktop.capture();
    QApplication::processEvents();
    const auto restarted = visible_overlays();
    expect(restarted.size() == screens.size(), "capture could not restart after using a secondary display");
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(restarted.back(), &escape);
    expect(expect_hidden(), "Escape did not close every display's capture overlay");
}

void test_compact_capture_toolbar() {
    QImage screenshot(310, 360, QImage::Format_RGB32);
    screenshot.fill(Qt::white);
    CaptureOverlay overlay(*QApplication::primaryScreen(), screenshot, CaptureColorFormat::rgb);
    overlay.setAttribute(Qt::WA_DeleteOnClose, false);
    overlay.resize(screenshot.size());
    overlay.show();
    drag_widget(overlay, {34, 25}, {267, 200});
    auto *panel = overlay.findChild<CapturePanel *>();
    expect(panel && overlay.rect().contains(panel->geometry()), "the grouped capture toolbar extended off the display");
    const auto row = [](QWidget &toolbar, const QString &label) {
        return panel_button(toolbar, label)->mapTo(&toolbar, QPoint()).y();
    };
    expect(row(*panel, QStringLiteral("编辑")) == row(*panel, QStringLiteral("贴图")) &&
           row(*panel, QStringLiteral("识别")) == row(*panel, QStringLiteral("译图")) &&
           row(*panel, QStringLiteral("识别")) > row(*panel, QStringLiteral("贴图")),
           "the capture toolbar broke up a group while wrapping");
    const QPoint point(243, 145);
    QMouseEvent move(QEvent::MouseMove, point, overlay.mapToGlobal(point), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&overlay, &move);
    auto *picker = overlay.findChild<QWidget *>("captureColorPicker");
    expect(picker && picker->isVisible() && !picker->geometry().intersects(panel->geometry()),
           "the color sampler covered the toolbar after wrapping");

    panel_button(*panel, QStringLiteral("编辑"))->click();
    auto *toolbar = overlay.findChild<QWidget *>("captureAnnotationToolbar");
    expect(toolbar && overlay.rect().contains(toolbar->geometry()), "the editor toolbar extended off the display");
    auto *text = panel_button(*toolbar, QStringLiteral("文本"));
    text->click();
    expect(text->isChecked() && !panel_button(*toolbar, QStringLiteral("画笔"))->isChecked() &&
           toolbar->findChild<QComboBox *>("imageTextFont")->isVisible() &&
           !toolbar->findChild<QSlider *>("annotationWidth")->isVisible() &&
           overlay.rect().contains(toolbar->geometry()), "switching to text clipped the compact toolbar");
}

void test_capture_annotation() {
    QImage screenshot(1280, 720, QImage::Format_RGB32);
    screenshot.setDevicePixelRatio(2);
    screenshot.fill(Qt::white);
    CaptureOverlay overlay(*QApplication::primaryScreen(), screenshot, CaptureColorFormat::rgb);
    overlay.setAttribute(Qt::WA_DeleteOnClose, false);
    overlay.resize(640, 360);
    overlay.show();
    drag_widget(overlay, {120, 85}, {249, 164});
    auto *panel = overlay.findChild<CapturePanel *>();
    expect(panel && panel->isVisible(), "the capture toolbar is missing");
    const auto begin_annotation = [&]() -> QWidget * {
        panel_button(*panel, QStringLiteral("编辑"))->click();
        const auto editors = overlay.findChildren<QWidget *>("captureAnnotation");
        for (auto *editor : editors) {
            if (editor->isVisible()) {
                expect(!editor->isWindow() && !panel->isVisible(), "annotation left the capture overlay");
                return editor;
            }
        }
        throw std::runtime_error("inline capture annotation did not open");
    };
    auto *editor = begin_annotation();
    auto *canvas = editor->findChild<QWidget *>("annotationCanvas");
    expect(canvas && canvas->geometry() == QRect(120, 85, 130, 80), "annotation canvas moved away from the selection");
    const auto selection = canvas->geometry();
    const auto overlay_frame = overlay.grab();
    const auto overlay_pixels = overlay_frame.toImage();
    const auto center = selection.center();
    const QPoint edge_samples[] = {{center.x(), selection.top() + 1}, {center.x(), selection.bottom() - 1},
                                   {selection.left() + 1, center.y()}, {selection.right() - 1, center.y()}};
    const auto selection_color = DesktopTheme::instance().colors(overlay).accent;
    for (const auto &point : edge_samples) {
        expect(overlay_pixels.pixelColor(point * overlay_frame.devicePixelRatio()) == selection_color,
               "the annotation canvas covered one side of the themed selection border");
        expect(overlay.childAt(point) == canvas, "the blue selection border blocked drawing near the edge");
    }
    auto *toolbar = editor->findChild<QWidget *>("captureAnnotationToolbar");
    expect(toolbar && toolbar->isVisible(), "inline annotation has no visible toolbar");
    const auto rendered_toolbar = toolbar->grab();
    const auto toolbar_pixels = rendered_toolbar.toImage();
    const auto ratio = rendered_toolbar.devicePixelRatio();
    for (auto *label : toolbar->findChildren<QLabel *>()) {
        const auto frame = toolbar_pixels.copy(QRect(label->mapTo(toolbar, QPoint()) * ratio, (QSizeF(label->size()) * ratio).toSize()));
        int darkest = 255;
        int lightest = 0;
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                const int brightness = qGray(frame.pixel(x, y));
                darkest = qMin(darkest, brightness);
                lightest = qMax(lightest, brightness);
            }
        }
        expect(lightest - darkest >= 80, "annotation toolbar text blends into its background");
    }
    for (const auto *button : editor->findChildren<QPushButton *>()) {
        expect(button->text() != QStringLiteral("保存"), "inline annotation offered a file save");
    }
    auto *width = editor->findChild<QSlider *>("annotationWidth");
    expect(width != nullptr, "inline annotation has no line width control");
    width->setValue(8);
    drag_widget(*canvas, {15, 22}, {70, 22});
    auto *undo = panel_button(*editor, QStringLiteral("撤销"));
    expect(undo->isEnabled(), "inline annotation did not record the stroke");
    undo->click();
    auto *redo = panel_button(*editor, QStringLiteral("重做"));
    expect(redo->isEnabled(), "inline annotation could not restore the stroke");
    redo->click();
    panel_button(*editor, QStringLiteral("完成编辑"))->click();
    expect(panel->isVisible() && overlay.isVisible() && !editor->isVisible(), "confirming annotation did not restore the capture toolbar");
    const QColor ink("#e14346");
    const auto marked = panel->image();
    expect(marked.size() == QSize(260, 160) && marked.pixelColor(60, 44) == ink && marked.pixelColor(0, 0) == Qt::white,
           "the toolbar did not get the annotation at the correct source pixel or included the preview border");

    editor = begin_annotation();
    canvas = editor->findChild<QWidget *>("annotationCanvas");
    expect(canvas != nullptr, "the annotation canvas did not reopen");
    drag_widget(*canvas, {15, 50}, {70, 50});
    panel_button(*editor, QStringLiteral("取消"))->click();
    expect(panel->isVisible() && panel->image() == marked, "cancelling an annotation changed the captured image");

    drag_widget(overlay, {120, 85}, {110, 75});
    const auto cropped = panel->image();
    const QPoint sample(80, 64);
    expect(cropped.size() == QSize(280, 180) && cropped.pixelColor(sample) == ink,
           "resizing the selection removed or stretched the annotation");
    panel_button(*panel, QStringLiteral("贴图"))->click();
    expect(!overlay.isVisible(), "pinning an annotation did not dismiss the capture overlay");
    for (auto *window : QApplication::topLevelWidgets()) {
        if (window->isVisible() && window->windowTitle() == QStringLiteral("AkOCR 贴图")) {
            const auto frame = window->grab();
            const auto content = window->contentsRect();
            const QPointF pin_sample = content.topLeft() + QPointF(double(sample.x()) * content.width() / cropped.width(),
                                                                  double(sample.y()) * content.height() / cropped.height());
            const auto color = frame.toImage().pixelColor((pin_sample * frame.devicePixelRatio()).toPoint());
            window->close();
            expect(color == ink, "the pinned image omitted the committed annotation");
            return;
        }
    }
    throw std::runtime_error("the annotated capture did not open as a pin");
}

void test_image_selection() {
    const QTemporaryDir directory;
    const auto filename = directory.filePath("capture.png");
    QImage image(1024, 1024, QImage::Format_RGB32);
    image.fill(Qt::white);
    expect(directory.isValid() && image.save(filename), "cannot create toolbar test image");
    const auto saved_settings = DesktopSettings::load();
    auto settings = task_fixture_settings(directory);
    auto incomplete = settings;
    incomplete.detector.clear();
    incomplete.save();
    DesktopApp desktop;
    QAction *select = nullptr;
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *menu = qobject_cast<QMenu *>(widget)) {
            for (auto *action : menu->actions()) {
                expect(!action->text().contains(QStringLiteral("剪贴板图片")), "clipboard import was still in the tray menu");
                if (action->text() == QStringLiteral("图片工作台…")) {
                    select = action;
                }
            }
        }
    }
    expect(select != nullptr, "image selection action is missing from the tray menu");
    select->trigger();
    ImageSelectionWindow *window = nullptr;
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *candidate = qobject_cast<ImageSelectionWindow *>(widget); candidate && candidate->isVisible()) {
            window = candidate;
            break;
        }
    }
    expect(window && window->isWindow() && window->windowTitle().contains(QStringLiteral("图片工作台")),
           "the image workspace did not open an independent window");
    auto *recognize = panel_button(*window, QStringLiteral("识别"));
    auto *text_tab = panel_button(*window, QStringLiteral("译文"));
    auto *image_tab = panel_button(*window, QStringLiteral("译图"));
    auto *choose = panel_button(*window, QStringLiteral("选择图片…"));
    expect(!recognize->isEnabled(), "recognition was available without an image");
    QTimer::singleShot(0, window, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            dialog->selectFile(filename);
            QMetaObject::invokeMethod(dialog, "accept");
        }
    });
    panel_button(*window, QStringLiteral("选择图片…"))->click();
    expect_disabled_hint(*recognize, QStringLiteral("检测模型"));
    expect(!text_tab->isEnabled() && !image_tab->isEnabled(), "translation actions were enabled without OCR");
    incomplete = settings;
    incomplete.translation.model.clear();
    incomplete.save();
    select->trigger();
    expect(recognize->isEnabled(), "missing translation model blocked OCR");
    expect_disabled_hint(*text_tab, QStringLiteral("GGUF"));
    expect_disabled_hint(*image_tab, QStringLiteral("GGUF"));
    settings.save();
    select->trigger();
    expect(image_tab->isEnabled(), "restoring the translation model did not reenable the workbench action");
    recognize->click();
    auto *progress = window->findChild<QWidget *>("imageSelectionProgress");
    auto *splitter = window->findChild<QSplitter *>();
    expect(!choose->isEnabled() && recognize->isChecked() && window->isVisible() &&
           progress && progress->isVisible() && splitter->widget(1)->isAncestorOf(progress),
           "workbench did not display progress in the right pane");
    image_tab->click();
    expect(image_tab->isChecked() && progress->isVisible() &&
           progress->findChild<QLabel *>()->text() == QStringLiteral("等待当前任务完成…"),
           "switching tasks during recognition did not leave the requested page waiting");
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (choose->isEnabled()) loop.quit();
    });
    poll.start(20);
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    loop.exec();
    auto *result = window->findChild<QPlainTextEdit *>();
    expect(choose->isEnabled() && image_tab->isChecked() && !progress->isVisible() &&
           result && result->toPlainText().contains("invalid-detector.onnx"),
           "switching tasks did not complete the requested page in the workbench");

    window->show_result(DesktopTask::translate_image, QStringLiteral("翻译结果"), "translation without an image", {}, 2);
    auto *failure = splitter->widget(1)->findChild<QPlainTextEdit *>();
    const auto *failure_status = window->findChild<QLabel *>("workbenchResultTitle");
    expect(image_tab->isChecked() && failure_status && failure_status->text() == QStringLiteral("译图失败") &&
           failure && failure->toPlainText().contains(QStringLiteral("2 处文字未能回贴")) &&
           !failure->toPlainText().contains("translation without an image"),
           "an empty translated image did not show its own failure");

    QImage translated(image.size(), QImage::Format_RGB32);
    translated.fill(Qt::red);
    const auto show_translation = [&](const QString &text, const QImage &draft) {
        window->show_result(DesktopTask::translate_image, QStringLiteral("翻译结果"), text, draft, 0);
        image_tab->click();
    };
    show_translation("translated text", translated);
    const auto previews = window->findChildren<ImagePreview *>();
    expect(previews.size() == 2 && image_tab->isChecked() && !window->findChild<QTabBar *>(),
           "the translated image did not open under the top-level task controls");
    auto *original = splitter->widget(0)->findChild<ImagePreview *>();
    auto *comparison = splitter->widget(1)->findChild<ImagePreview *>();
    expect(original && comparison, "original and translated canvases are missing");
    splitter->setSizes({530, 290});
    QApplication::processEvents();
    expect(image_tab->mapToGlobal(QPoint(0, image_tab->height())).y() <= original->mapToGlobal(QPoint()).y() &&
           original->mapToGlobal(QPoint()).y() == comparison->mapToGlobal(QPoint()).y() &&
           original->height() == comparison->height(), "result controls reduced or misaligned the comparison canvas");

    const auto sample = [](const ImagePreview &preview, const QPointF &point) {
        const auto area = preview.image_rect();
        return QPointF((point.x() - area.left()) / area.width(), (point.y() - area.top()) / area.height());
    };
    const auto same_region = [&] {
        return original->image_rect().size() == comparison->image_rect().size() &&
            (sample(*original, QRectF(original->rect()).center()) -
             sample(*comparison, QRectF(comparison->rect()).center())).manhattanLength() < 1e-6;
    };
    auto *reset = panel_button(*window, QStringLiteral("重置缩放"));
    expect(reset->isHidden(), "the reset control was shown before zooming");
    const auto preview_size = original->size();
    const auto anchor = original->rect().center() + QPoint(20, 9);
    const auto before = sample(*original, anchor);
    const auto initial_width = comparison->image_rect().width();
    QWheelEvent zoom(anchor, original->mapToGlobal(anchor), QPoint(), QPoint(0, 360), Qt::NoButton,
                     Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(original, &zoom);
    QApplication::processEvents();
    expect(reset->isVisible() && original->size() == preview_size, "the reset control was missing or resized the preview");
    expect(comparison->image_rect().width() > initial_width && same_region() &&
           (sample(*original, anchor) - before).manhattanLength() < 1e-6, "mouse-anchored zoom did not update both previews");

    const auto center = comparison->rect().center();
    const auto panned = center - QPoint(34, 25);
    const auto before_pan = sample(*comparison, center);
    QMouseEvent press(QEvent::MouseButtonPress, center, comparison->mapToGlobal(center), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, panned, comparison->mapToGlobal(panned), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, panned, comparison->mapToGlobal(panned), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(comparison, &press);
    QApplication::sendEvent(comparison, &move);
    QApplication::sendEvent(comparison, &release);
    expect(same_region() && sample(*comparison, center) != before_pan, "panning the comparison did not move the original");
    text_tab->click();
    auto *transcript = splitter->widget(1)->findChild<QPlainTextEdit *>();
    expect(transcript && transcript->toPlainText() == "translated text" && !progress->isVisible(),
           "the translated image's transcript did not open from cache");
    image_tab->click();
    QApplication::processEvents();
    comparison = splitter->widget(1)->findChild<ImagePreview *>();
    expect(comparison && comparison->isVisible() && same_region() && comparison->image().pixelColor(0, 0) == QColor(Qt::red),
           "returning to the translated image did not restore the comparison");
    QWheelEvent zoom_out(center, comparison->mapToGlobal(center), QPoint(), QPoint(0, -360), Qt::NoButton,
                         Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(comparison, &zoom_out);
    expect(qAbs(original->image_rect().width() - initial_width) < 1e-6 && same_region(),
           "zooming out on the translated image did not restore both previews");
    expect(reset->isHidden(), "the reset control was shown at fit scale");
    QApplication::sendEvent(original, &zoom);
    expect(reset->isVisible() && reset->text().contains('%'), "zoom status did not show the current scale");
    reset->click();
    expect(qAbs(original->image_rect().width() - initial_width) < 1e-6 && same_region(),
           "fit to window did not reset both previews");
    expect(reset->isHidden(), "resetting the zoom did not hide the reset control");

    const auto save_reference = [&](const QString &destination) {
        QTimer::singleShot(0, window, [&] {
            if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                dialog->selectFile(destination);
                QMetaObject::invokeMethod(dialog, "accept");
            }
        });
        panel_button(*window, QStringLiteral("保存图片"))->click();
        return QImage(destination);
    };
    auto *stage = panel_button(*splitter->widget(1), QStringLiteral("暂存到左侧"));
    auto *save = panel_button(*splitter->widget(0), QStringLiteral("保存图片"));
    expect(save->mapToGlobal(QPoint()).y() == stage->mapToGlobal(QPoint()).y(),
           "the draft and reference actions were not aligned below their own previews");
    auto *right_copy = panel_button(*splitter->widget(1), QStringLiteral("复制图片"));
    right_copy->click();
    expect(QApplication::clipboard()->image() == translated, "the right copy action copied the wrong pane");
    expect(stage->isVisible() && original->image().pixelColor(0, 0) == QColor(Qt::white),
           "showing the image draft replaced the reference before staging");
    expect(save_reference(directory.filePath("before-staging.png")).pixelColor(0, 0) == QColor(Qt::white),
           "saving before staging did not export the left reference");
    stage->click();
    expect(!stage->isVisible() && window->findChildren<ImagePreview *>().size() == 1 &&
           original->image().pixelColor(0, 0) == QColor(Qt::red), "staging did not promote the draft to the left reference");
    expect(QImage(filename).pixelColor(0, 0) == QColor(Qt::white), "staging overwrote the source file");
    expect(save_reference(directory.filePath("after-staging.png")).pixelColor(0, 0) == QColor(Qt::red),
           "saving after staging did not export the new reference");
    const auto reference_shortcut = [window](Qt::Key key) {
        window->activateWindow();
        QApplication::processEvents();
        QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
        QApplication::sendEvent(window, &event);
    };
    reference_shortcut(Qt::Key_Z);
    expect(original->image().pixelColor(0, 0) == QColor(Qt::white), "Ctrl+Z did not restore the previous reference");
    expect(save_reference(directory.filePath("after-undo.png")).pixelColor(0, 0) == QColor(Qt::white),
           "saving after undo did not use the restored reference");
    reference_shortcut(Qt::Key_Y);
    expect(original->image() == translated, "Ctrl+Y did not restore the staged reference");
    panel_button(*splitter->widget(0), QStringLiteral("撤销暂存"))->click();
    expect(original->image().pixelColor(0, 0) == QColor(Qt::white), "the undo button did not restore the previous reference");
    panel_button(*splitter->widget(0), QStringLiteral("重做暂存"))->click();
    expect(original->image() == translated, "the redo button did not restore the staged reference");

    panel_button(*window, QStringLiteral("编辑"))->click();
    auto *annotation = QApplication::activeModalWidget();
    auto *canvas = annotation ? annotation->findChild<QWidget *>("annotationCanvas") : nullptr;
    expect(canvas && annotation->windowTitle() == QStringLiteral("AkOCR 图片编辑"),
           "the workbench did not open the image editor");
    const auto stroke = canvas->rect().center();
    const auto stroke_end = stroke + QPoint(28, 12);
    QMouseEvent mark(QEvent::MouseButtonPress, stroke, canvas->mapToGlobal(stroke), Qt::LeftButton,
                     Qt::LeftButton, Qt::NoModifier);
    QMouseEvent end_mark(QEvent::MouseButtonRelease, stroke_end, canvas->mapToGlobal(stroke_end), Qt::LeftButton,
                         Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &mark);
    QApplication::sendEvent(canvas, &end_mark);
    panel_button(*annotation, QStringLiteral("完成编辑"))->click();
    auto *marked = splitter->widget(1)->findChild<ImagePreview *>();
    auto *edit_result = panel_button(*window, QStringLiteral("编辑结果"));
    expect(marked && stage->isVisible() && edit_result->isVisible() && edit_result->isChecked(),
           "finishing the edit did not show the right-side draft");
    expect(original->image() == translated && marked->image().pixelColor(0, 0) == QColor(Qt::red) &&
           marked->image().convertToFormat(QImage::Format_RGB32) != translated,
           "annotation did not draw on a copy of the left reference");
    const auto marked_image = marked->image();
    stage->click();
    expect(original->image() == marked_image, "staging the annotation did not update the reference");
    reference_shortcut(Qt::Key_Z);
    expect(original->image() == translated, "undo did not return from the annotation to the staged translation");
    reference_shortcut(Qt::Key_Z);
    expect(original->image().pixelColor(0, 0) == QColor(Qt::white), "undo did not go back through both staged versions");
    reference_shortcut(Qt::Key_Y);
    expect(original->image() == translated, "redo did not advance to the next version");
    QImage replacement(image.size(), QImage::Format_RGB32);
    replacement.fill(Qt::green);
    show_translation("another translation", replacement);
    stage->click();
    reference_shortcut(Qt::Key_Y);
    expect(original->image() == replacement, "staging a new draft after undo did not discard the old redo history");

    show_translation("discarded translation", translated);
    QApplication::processEvents();
    const int compared_width = original->width();
    auto *discard = panel_button(*window, QStringLiteral("丢弃草稿"));
    expect(discard->isVisible() && stage->isVisible(), "discard was not available for the draft");
    discard->click();
    QApplication::processEvents();
    expect(splitter->widget(1)->isHidden() && !discard->isVisible() && !stage->isVisible() &&
           original->width() > compared_width && original->image() == replacement,
           "discarding a draft did not restore the full left reference view");
    reference_shortcut(Qt::Key_Z);
    expect(original->image() == translated, "discarding a draft changed the reference history");
    reference_shortcut(Qt::Key_Y);
    expect(original->image() == replacement, "discarding a draft removed the redo version");

    window->show_result(DesktopTask::recognize, QStringLiteral("识别结果"), "temporary OCR text", {}, 0);
    recognize->click();
    expect(!stage->isVisible() && panel_button(*window, QStringLiteral("关闭结果"))->isVisible(),
           "discarded draft returned when displaying an OCR result");
    discard->click();
    expect(splitter->widget(1)->isHidden(), "closing a text result did not dismiss the right panel");
    window->close();
    select->trigger();
    expect(window->isVisible() && recognize->isEnabled(), "reopening image selection did not restore the workspace");

    if (QApplication::platformName() == "offscreen") {
        QImage screenshot(240, 160, QImage::Format_RGB32);
        screenshot.fill(Qt::blue);
        CaptureOverlay capture(*QApplication::primaryScreen(), screenshot, CaptureColorFormat::rgb);
        capture.setAttribute(Qt::WA_DeleteOnClose, false);
        capture.resize(screenshot.size());
        capture.show();
        capture.activateWindow();
        drag_widget(capture, {10, 20}, {89, 59});
        QApplication::processEvents();
        QKeyEvent copy(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
        QApplication::sendEvent(&capture, &copy);
        const auto copied = QApplication::clipboard()->image();
        expect(copied.size() == QSize(80, 40) && copied.pixelColor(0, 0) == QColor(Qt::blue),
               "Ctrl+C did not copy the selected screenshot pixels");
        expect(!capture.isVisible(), "copying did not dismiss the screenshot overlay");

        show_translation("translated text", translated);
        window->activateWindow();
        QApplication::processEvents();
        QKeyEvent paste(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier);
        QApplication::sendEvent(window, &paste);
        QEventLoop shortcut;
        QTimer::singleShot(180, &shortcut, &QEventLoop::quit);
        shortcut.exec();
        expect(original->image() == copied && recognize->isEnabled() && !stage->isVisible(),
               "Ctrl+V did not replace the workspace reference with the copied screenshot");
        reference_shortcut(Qt::Key_Z);
        expect(original->image() == copied, "undo crossed into the previous image after pasting a new reference");

        QApplication::clipboard()->setText("text only");
        panel_button(*window, QStringLiteral("粘贴图片"))->click();
        const auto *status = window->findChild<QLabel *>("imageSelectionStatus");
        expect(original->image() == copied && status && status->text() == QStringLiteral("剪贴板里没有图片。"),
               "pasting clipboard text replaced the reference or hid the error");
    }
    saved_settings.save();
}

void test_annotation_width() {
    QWidget parent;
    parent.show();
    QImage image(480, 360, QImage::Format_RGB32);
    image.fill(Qt::white);
    const QColor background("#76c5bb");
    image.setPixelColor(240, 54, background);
    QImage output;
    open_annotation_window(image, &parent, [&](QImage result) { output = std::move(result); });
    auto *editor = QApplication::activeModalWidget();
    auto *canvas = editor ? editor->findChild<QWidget *>("annotationCanvas") : nullptr;
    auto *slider = editor ? editor->findChild<QSlider *>("annotationWidth") : nullptr;
    expect(canvas && slider && slider->value() == 3, "the annotation line width control is missing");

    const auto fitted = image.size().scaled(canvas->size(), Qt::KeepAspectRatio);
    const QRectF area(QPointF((canvas->width() - fitted.width()) / 2.0, (canvas->height() - fitted.height()) / 2.0), fitted);
    const auto point = [&](double x, double y) {
        return (area.topLeft() + QPointF(x * area.width(), y * area.height())).toPoint();
    };
    const auto draw = [&](const QPoint &start, const QPoint &end) {
        QMouseEvent press(QEvent::MouseButtonPress, start, canvas->mapToGlobal(start), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, end, canvas->mapToGlobal(end), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &press);
        QApplication::sendEvent(canvas, &release);
    };
    const auto scroll = [&](const QPoint &where, int delta) {
        QWheelEvent wheel(where, canvas->mapToGlobal(where), QPoint(), QPoint(0, delta), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas, &wheel);
    };

    const auto cursor_diameter = [&](const QColor &center_color) {
        const auto cursor = canvas->cursor();
        expect(cursor.shape() == Qt::BitmapCursor, "the brush was not shown as a custom cursor");
        const auto pixmap = cursor.pixmap();
        const auto pixels = pixmap.toImage();
        const auto center = pixels.rect().center();
        const auto hotspot = QPointF(cursor.hotSpot()) * pixmap.devicePixelRatio();
        expect((hotspot - center).manhattanLength() <= 2.0, "the brush cursor was not centered on the pointer");
        expect(pixels.pixelColor(center) == center_color, "the brush cursor center did not match its tool");
        int left = 0;
        while (left < center.x() && pixels.pixelColor(left, center.y()).alpha() == 0) {
            ++left;
        }
        return (2 * (center.x() - left) + 1) / pixmap.devicePixelRatio();
    };

    scroll(point(0.15, 0.15), 120);
    expect(slider->value() == 4, "wheel did not change the pen width");
    const QColor pen_color("#e14346");
    slider->setValue(11);
    const auto small_pen = cursor_diameter(pen_color);
    slider->setValue(22);
    const auto large_pen = cursor_diameter(pen_color);
    expect(qAbs(large_pen - small_pen - 11 * area.width() / image.width()) <= 2.0,
           "the pen cursor did not follow the visible brush width");
    slider->setValue(11);
    draw(point(0.15, 0.15), point(0.65, 0.15));

    panel_button(*editor, QStringLiteral("矩形"))->click();
    slider->setValue(5);
    draw(point(0.20, 0.30), point(0.65, 0.55));
    const auto rectangle_edge = point(0.40, 0.30);
    scroll(rectangle_edge, 360);
    expect(slider->value() == 8, "wheel did not resize the drawn rectangle");

    panel_button(*editor, QStringLiteral("箭头"))->click();
    slider->setValue(3);
    draw(point(0.15, 0.75), point(0.85, 0.75));
    const auto arrow_line = point(0.40, 0.75);
    scroll(rectangle_edge, 480);
    expect(slider->value() == 12, "wheel did not target the hovered rectangle");
    slider->setValue(18);
    panel_button(*editor, QStringLiteral("撤销"))->click();
    expect(slider->value() == 12, "undo did not restore the rectangle's previous width");
    panel_button(*editor, QStringLiteral("重做"))->click();
    expect(slider->value() == 18, "redo did not reapply the rectangle's width change");
    panel_button(*editor, QStringLiteral("撤销"))->click();
    draw(arrow_line, arrow_line);
    expect(slider->value() == 3, "clicking an existing arrow did not restore its own width");
    scroll(arrow_line, 720);
    expect(slider->value() == 9, "wheel did not resize the selected arrow");
    panel_button(*editor, QStringLiteral("画笔"))->click();
    draw(arrow_line, arrow_line);
    expect(slider->value() == 9, "the selected shape did not expose its own width in pen mode");
    const auto blank = point(0.86, 0.88);
    draw(blank, blank);
    expect(slider->value() == 3, "clicking an empty area did not restore the current brush width");

    panel_button(*editor, QStringLiteral("橡皮擦"))->click();
    expect(slider->value() > 3, "the eraser did not use its own width");
    slider->setValue(30);
    const auto eraser_diameter = cursor_diameter(Qt::transparent);
    scroll(blank, 1200);
    expect(slider->value() == 40 &&
           qAbs(cursor_diameter(Qt::transparent) - eraser_diameter - 10 * area.width() / image.width()) <= 2.0,
           "the eraser ring did not resize with the wheel");
    slider->setValue(30);
    const auto before_erasing = canvas->grab().toImage();
    drag_widget(*canvas, point(0.5, 0.1), point(0.5, 0.82));
    const auto after_erasing = canvas->grab().toImage();
    expect(before_erasing != after_erasing, "the eraser did not change the canvas");
    panel_button(*editor, QStringLiteral("撤销"))->click();
    expect(canvas->grab().toImage() == before_erasing, "undo did not restore the erased strokes");
    panel_button(*editor, QStringLiteral("重做"))->click();
    expect(canvas->grab().toImage() == after_erasing, "redo did not erase the strokes again");

    panel_button(*editor, QStringLiteral("完成编辑"))->click();
    expect(output.size() == image.size(), "annotation did not produce output");
    const auto expect_width = [&](double row, int width) {
        const int x = qRound(image.width() * 0.40);
        const int y = qRound(image.height() * row);
        int colored = 0;
        for (int offset = -22; offset <= 22; ++offset) {
            if (output.pixelColor(x, y + offset).green() < 220) {
                ++colored;
            }
        }
        expect(qAbs(colored - width) <= 2, "annotation export did not retain its individual stroke width");
    };
    expect_width(0.15, 11);
    expect_width(0.30, 12);
    expect_width(0.75, 9);
    expect(output.pixelColor(240, 54) == background && output.pixelColor(240, 108) == QColor(Qt::white) &&
           output.pixelColor(240, 198) == QColor(Qt::white) && output.pixelColor(240, 270) == QColor(Qt::white),
           "export did not erase the pen, rectangle and arrow while preserving the original pixels");
    expect(output.pixelColor(qRound(image.width() * 0.86), qRound(image.height() * 0.88)) == QColor(Qt::white),
           "clearing a selection left an unwanted brush mark");
}

void test_annotation_handles() {
    QWidget parent;
    parent.show();
    QImage image(480, 360, QImage::Format_RGB32);
    image.fill(Qt::white);
    QImage exported;
    open_annotation_window(image, &parent, [&](QImage result) { exported = std::move(result); });
    auto *editor = QApplication::activeModalWidget();
    auto *canvas = editor ? editor->findChild<QWidget *>("annotationCanvas") : nullptr;
    expect(canvas, "cannot open the shape editor");
    editor->activateWindow();
    QApplication::processEvents();
    auto *redo = panel_button(*editor, QStringLiteral("重做"));

    const auto fitted = image.size().scaled(canvas->size(), Qt::KeepAspectRatio);
    const QRectF area(QPointF((canvas->width() - fitted.width()) / 2.0, (canvas->height() - fitted.height()) / 2.0), fitted);
    const auto point = [&](double x, double y) {
        return (area.topLeft() + QPointF(x * area.width(), y * area.height())).toPoint();
    };
    const auto drag = [&](const QPoint &start, const QPoint &end) {
        drag_widget(*canvas, start, end);
    };
    const auto press_key = [&](Qt::Key key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
        QApplication::sendEvent(canvas, &event);
    };
    const auto frame = [&] { return canvas->grab().toImage(); };

    panel_button(*editor, QStringLiteral("箭头"))->click();
    const auto start = point(0.18, 0.26);
    const auto end = point(0.58, 0.26);
    drag(start, end);
    const auto initial_arrow = frame();
    drag(end, point(0.68, 0.14));
    const auto rotated_arrow = frame();
    expect(rotated_arrow != initial_arrow, "dragging the arrow head did not change its direction");
    drag(start, point(0.16, 0.40));
    const auto moved_arrow = frame();
    expect(moved_arrow != rotated_arrow, "dragging the arrow tail did not change the arrow");
    press_key(Qt::Key_Z);
    expect(frame() == rotated_arrow, "Ctrl+Z did not undo the arrow tail edit");
    press_key(Qt::Key_Z);
    expect(frame() == initial_arrow, "Ctrl+Z did not undo the arrow head edit");
    press_key(Qt::Key_Y);
    press_key(Qt::Key_Y);
    expect(frame() == moved_arrow, "Ctrl+Y did not restore both endpoint edits");
    drag(point(0.42, 0.27), point(0.54, 0.30));
    const auto translated_arrow = frame();
    expect(translated_arrow != moved_arrow, "dragging the arrow body did not move it");
    press_key(Qt::Key_Z);
    expect(frame() == moved_arrow, "undo did not restore the arrow's original position");
    press_key(Qt::Key_Y);
    expect(frame() == translated_arrow, "redo did not restore the arrow body drag");

    panel_button(*editor, QStringLiteral("矩形"))->click();
    const auto arrow_only = frame();
    drag(point(0.30, 0.58), point(0.63, 0.82));
    const auto initial_rectangle = frame();
    const auto corner = point(0.63, 0.58);
    drag(corner, point(0.78, 0.48));
    const auto resized_rectangle = frame();
    expect(resized_rectangle != initial_rectangle, "dragging the rectangle corner did not resize it");
    press_key(Qt::Key_Z);
    expect(frame() == initial_rectangle, "undo did not restore the original rectangle");
    press_key(Qt::Key_Z);
    expect(frame() == arrow_only, "undo did not remove the just-created rectangle");
    press_key(Qt::Key_Y);
    expect(frame() == initial_rectangle, "redo did not restore the rectangle creation");
    press_key(Qt::Key_Y);
    expect(frame() == resized_rectangle, "redo did not restore the rectangle corner edit");
    press_key(Qt::Key_Z);
    drag(corner, point(0.73, 0.51));
    expect(!redo->isEnabled(), "editing a control point after undo did not clear redo history");
    const auto before_edge_drag = frame();
    drag(point(0.52, 0.51), point(0.55, 0.47));
    const auto after_edge_drag = frame();
    expect(after_edge_drag != before_edge_drag, "dragging the rectangle edge did not resize it");
    press_key(Qt::Key_Z);
    expect(frame() == before_edge_drag, "undo did not restore the rectangle edge");
    press_key(Qt::Key_Y);
    expect(frame() == after_edge_drag, "redo did not restore the rectangle edge drag");
    drag(point(0.73, 0.65), point(0.82, 0.68));
    drag(point(0.60, 0.82), point(0.58, 0.89));
    drag(point(0.30, 0.72), point(0.25, 0.74));

    panel_button(*editor, QStringLiteral("完成编辑"))->click();
    expect(exported.size() == image.size(), "the edited shapes were not exported");
    const auto has_stroke = [&](double x, double y) {
        const QPoint sample(qRound(x * image.width()), qRound(y * image.height()));
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (exported.pixelColor(sample + QPoint(dx, dy)).green() < 200) {
                    return true;
                }
            }
        }
        return false;
    };
    expect(has_stroke(0.28, 0.43) && has_stroke(0.80, 0.17) && !has_stroke(0.16, 0.40) && !has_stroke(0.68, 0.14),
           "export did not translate both arrow endpoints together");
    expect(has_stroke(0.25, 0.47) && has_stroke(0.82, 0.47) && has_stroke(0.25, 0.89) && has_stroke(0.82, 0.89) &&
           !has_stroke(0.52, 0.51) && !has_stroke(0.73, 0.65) && !has_stroke(0.60, 0.82) && !has_stroke(0.30, 0.72),
           "export did not replace all four resized rectangle edges");
    expect(exported.pixelColor(qRound(image.width() * 0.82) + 3, qRound(image.height() * 0.47) - 3) == QColor(Qt::white),
           "rectangle control points leaked into the exported image");
}

std::unique_ptr<QWidget> open_pin(const QImage &image) {
    pin_desktop_image(image, QApplication::primaryScreen()->availableGeometry().center());
    for (auto *window : QApplication::topLevelWidgets()) {
        if (window->isVisible() && window->windowTitle() == QStringLiteral("AkOCR 贴图")) {
            return std::unique_ptr<QWidget>(window);
        }
    }
    throw std::runtime_error("pinned image did not open");
}

bool trigger_pin_action(QWidget &pin, const QString &action_name) {
    bool found = false;
    QTimer::singleShot(0, &pin, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) return;
        for (auto *action : menu->actions()) {
            if (action->text() == action_name) {
                found = true;
                menu->setActiveAction(action);
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &enter);
                break;
            }
        }
        if (menu->isVisible()) menu->close();
    });
    const auto position = pin.contentsRect().center();
    QMouseEvent press(QEvent::MouseButtonPress, position, pin.mapToGlobal(position),
                      Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(&pin, &press);
    return found;
}

void test_image_text_tool() {
    const QColor background("#c1d8ea");
    QImage original(400, 250, QImage::Format_RGB32);
    original.fill(background);
    const auto has_text_ink = [](const QImage &image, const QRect &area, const QColor &color = QColor("#e14346")) {
        for (int y = area.top(); y <= area.bottom(); ++y) {
            for (int x = area.left(); x <= area.right(); ++x) {
                const auto pixel = image.pixel(x, y);
                if (qAbs(qRed(pixel) - color.red()) < 40 && qAbs(qGreen(pixel) - color.green()) < 40 &&
                    qAbs(qBlue(pixel) - color.blue()) < 40) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto select_text = [](QWidget &toolbar, QWidget &canvas) {
        auto *tool = panel_button(toolbar, QStringLiteral("文本"));
        tool->click();
        expect(tool->isChecked(), "the text tool button was not selected");
        auto *frame = canvas.findChild<QWidget *>("imageTextFrame");
        auto *input = frame ? frame->findChild<QPlainTextEdit *>("imageTextInput") : nullptr;
        expect(input && !frame->isVisible() && frame->parentWidget() == &canvas,
               "the text field did not wait for a click in the canvas");
        return input;
    };
    const auto expect_visible_text = [&](QWidget &canvas, QPlainTextEdit &input, const QColor &color = QColor("#e14346")) {
        expect(input.updatesEnabled(), "the inline input inherited disabled updates");
        const auto *viewport = input.viewport();
        const auto global = viewport->mapToGlobal(QPoint());
        QImage pixels;
        if (input.window() != canvas.window() && QApplication::platformName() == "windows") {
            // Sample the composed pin instead of forcing a paint with a widget grab.
            QEventLoop settle;
            QTimer::singleShot(50, &settle, &QEventLoop::quit);
            settle.exec();
            auto *screen = input.screen();
            const auto origin = global - screen->geometry().topLeft();
            pixels = screen->grabWindow(0, origin.x(), origin.y(), viewport->width(), viewport->height()).toImage();
        } else {
            const auto frame = canvas.grab();
            const auto ratio = frame.devicePixelRatio();
            pixels = frame.toImage().copy(QRect(canvas.mapFromGlobal(global) * ratio, (QSizeF(viewport->size()) * ratio).toSize()));
        }
        expect(!pixels.isNull() && has_text_ink(pixels, pixels.rect(), color),
               "the inline input did not show the selected text color before confirmation");
        int original_pixels = 0;
        for (int y = 0; y < pixels.height(); ++y) {
            for (int x = 0; x < pixels.width(); ++x) {
                original_pixels += pixels.pixelColor(x, y) == background;
            }
        }
        expect(original_pixels > pixels.width() * pixels.height() / 4, "the input filled the background behind the text");
    };
    const auto type_text = [&expect_visible_text](QWidget &canvas, QPlainTextEdit &input, QPoint point,
                                                  const QString &text, const QColor &color = QColor("#e14346")) {
        drag_widget(canvas, point, point);
        QApplication::processEvents();
        expect(input.isVisible() && input.window()->focusWidget() == &input,
               "clicking the canvas did not focus text input");
        const auto offset = input.parentWidget()->mapToGlobal(QPoint()) - canvas.mapToGlobal(point);
        expect(qAbs(offset.x()) <= 6 && qAbs(offset.y()) <= 6, "text input did not open at the click position");
        QInputMethodEvent preedit(QStringLiteral("zhong"), {});
        QApplication::sendEvent(&input, &preedit);
        expect(input.toPlainText().isEmpty(), "IME composition committed before confirmation");
        expect_visible_text(canvas, input, color);

        QInputMethodEvent entry;
        entry.setCommitString(text);
        QApplication::sendEvent(&input, &entry);
        expect(input.toPlainText() == text, "the text field did not accept mixed-script input");
        expect_visible_text(canvas, input, color);
    };
    const auto choose_color = [](QWidget &toolbar, const QColor &color) {
        auto *button = panel_button(toolbar, QStringLiteral("颜色"));
        bool selected = false;
        QTimer::singleShot(50, button, [&] {
            if (auto *dialog = qobject_cast<QColorDialog *>(QApplication::activeModalWidget())) {
                dialog->setCurrentColor(color);
                selected = true;
                dialog->accept();
            }
        });
        button->click();
        expect(selected, "the annotation color picker did not open");
        QApplication::processEvents();
    };
    const auto scroll = [](QWidget &target, QPoint point, int delta) {
        QWheelEvent event(point, target.mapToGlobal(point), QPoint(), QPoint(0, delta), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&target, &event);
    };

    {
        QWidget parent;
        parent.show();
        QImage result;
        open_annotation_window(original, &parent, [&](QImage image) { result = std::move(image); });
        auto *canvas = parent.findChild<QWidget *>("annotationCanvas");
        expect(canvas, "the image editor did not open");
        auto &editor = *canvas->window();
        auto *input = select_text(editor, *canvas);
        auto *font = editor.findChild<QComboBox *>("imageTextFont");
        auto *font_size = editor.findChild<QSpinBox *>("imageTextSize");
        expect(font && font_size && font->currentData().toString() == QStringLiteral("Microsoft YaHei"),
               "the text tool did not default to Microsoft YaHei");
        const auto simsun = font->findText(QStringLiteral("宋体"));
        const auto times = font->findText(QStringLiteral("Times New Roman"));
        expect(simsun >= 0 && font->itemData(simsun).toString() == QStringLiteral("SimSun") &&
               times >= 0 && font->itemData(times).toString() == QStringLiteral("Times New Roman"),
               "SimSun and Times New Roman were not offered as separate fonts");

        const auto displayed = original.size().scaled(canvas->size(), Qt::KeepAspectRatio);
        const QPoint offset((canvas->width() - displayed.width()) / 2, (canvas->height() - displayed.height()) / 2);
        const auto at = [&](int x, int y) {
            return offset + QPoint(x * displayed.width() / original.width(), y * displayed.height() / original.height());
        };
        const auto original_size = font_size->value();
        scroll(*canvas, at(35, 45), 120);
        expect(font_size->value() > original_size, "scrolling the canvas did not increase text size");
        type_text(*canvas, *input, at(35, 45), QStringLiteral("说明 Guide"));
        expect(input->font().family() == QStringLiteral("Microsoft YaHei"), "the draft did not use the default font");
        const int enlarged_font = input->font().pixelSize();
        scroll(*input, input->rect().center(), -120);
        expect(font_size->value() == original_size && input->font().pixelSize() < enlarged_font && input->isVisible(),
               "scrolling the input did not resize the active text");

        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(input, &enter);
        expect(input->isVisible() && input->toPlainText() == QStringLiteral("说明 Guide\n"),
               "Enter did not start a new line in the active draft");
        input->insertPlainText(QStringLiteral("第二行"));
        auto &frame = *input->parentWidget();
        const auto origin = frame.mapToGlobal(QPoint());
        const QPoint edge(2, frame.height() / 2);
        const QPoint move(24, 16);
        drag_widget(frame, edge, edge + move);
        expect(frame.mapToGlobal(QPoint()) == origin + move, "dragging an edge did not move the text frame");

        const auto moved = frame.mapToGlobal(QPoint());
        const QPoint corner = frame.rect().bottomRight() - QPoint(2, 2);
        drag_widget(frame, corner, corner + QPoint(25, 20));
        expect(font_size->value() > original_size && frame.mapToGlobal(QPoint()) == moved &&
               input->toPlainText() == QStringLiteral("说明 Guide\n第二行"),
               "dragging a corner did not enlarge the entire draft around the opposite corner");
        expect_visible_text(*canvas, *input);

        editor.activateWindow();
        font_size->setFocus(Qt::MouseFocusReason);
        QApplication::processEvents();
        expect(!frame.isVisible(), "moving focus away did not commit the multiline label");
        auto *copy = panel_button(editor, QStringLiteral("复制"));
        copy->click();
        const auto committed = QApplication::clipboard()->image();
        expect(has_text_ink(committed, QRect(53, 62, 155, 37)) && has_text_ink(committed, QRect(53, 106, 140, 39)),
               "the two lines were not exported at the moved position");
        panel_button(editor, QStringLiteral("撤销"))->click();
        copy->click();
        expect(!has_text_ink(QApplication::clipboard()->image(), original.rect()), "undo did not remove the entire text object");
        panel_button(editor, QStringLiteral("重做"))->click();
        copy->click();
        expect(QApplication::clipboard()->image() == committed, "redo did not restore both lines and their geometry");
        scroll(*canvas, at(75, 75), 480);
        copy->click();
        expect(QApplication::clipboard()->image() != committed, "scrolling over a confirmed label did not resize it");
        panel_button(editor, QStringLiteral("撤销"))->click();

        font->setCurrentText(QStringLiteral("Times New Roman"));
        font_size->setValue(46);
        const QColor green("#0a833d");
        const QColor purple("#822bc5");
        choose_color(editor, green);
        type_text(*canvas, *input, at(215, 165), QStringLiteral("Title"), green);
        choose_color(editor, purple);
        expect(input->isVisible() && input->toPlainText() == QStringLiteral("Title"),
               "choosing a color committed the active draft");
        expect_visible_text(*canvas, *input, purple);
        expect(input->font().family() == QStringLiteral("Times New Roman"), "the draft did not use the selected font");
        panel_button(editor, QStringLiteral("完成编辑"))->click();
        expect(result.size() == original.size() && has_text_ink(result, QRect(53, 62, 150, 40)) &&
               has_text_ink(result, QRect(210, 165, 160, 55), purple), "finishing did not export both text objects in their colors");
    }

    {
        CaptureOverlay overlay(*QApplication::primaryScreen(), original, CaptureColorFormat::rgb);
        overlay.setAttribute(Qt::WA_DeleteOnClose, false);
        overlay.resize(original.size());
        overlay.show();
        drag_widget(overlay, {32, 28}, {347, 207});
        auto *panel = overlay.findChild<CapturePanel *>();
        expect(panel, "the screenshot selection did not open");
        panel_button(*panel, QStringLiteral("编辑"))->click();
        auto *editor = overlay.findChild<QWidget *>("captureAnnotation");
        auto *canvas = editor ? editor->findChild<QWidget *>("annotationCanvas") : nullptr;
        expect(canvas, "the screenshot editor did not open");
        auto *input = select_text(*editor, *canvas);
        const QColor blue("#214ba5");
        choose_color(*editor, blue);
        type_text(*canvas, *input, {30, 45}, QStringLiteral("文本 OCR"), blue);
        drag_widget(*canvas, {280, 140}, {280, 140});
        expect(!input->isVisible(), "clicking outside the text frame did not commit the draft");
        panel_button(*editor, QStringLiteral("完成编辑"))->click();
        expect(has_text_ink(panel->image(), QRect(29, 44, 150, 50), blue), "the screenshot crop did not receive the selected text color");
    }

    {
        auto pin = open_pin(original);
        expect(trigger_pin_action(*pin, QStringLiteral("编辑")), "the pin editor did not open");
        auto *canvas = pin->findChild<QWidget *>("annotationCanvas");
        auto *toolbar = pin->findChild<QWidget *>("pinAnnotationToolbar");
        expect(canvas && toolbar, "the pin markup widgets did not open");
        auto *input = select_text(*toolbar, *canvas);
        type_text(*canvas, *input, {canvas->width() / 5, canvas->height() / 4}, QStringLiteral("贴图 Pin"));
        const QColor purple("#822bc5");
        choose_color(*toolbar, purple);
        expect(input->isVisible() && input->toPlainText() == QStringLiteral("贴图 Pin"),
               "changing color closed the pinned text draft");
        const int text_size = input->font().pixelSize();
        scroll(*input, input->rect().center(), 240);
        expect(input->font().pixelSize() > text_size, "scrolling the pinned input did not enlarge the text");
        expect_visible_text(*canvas, *input, purple);

        auto &box = *input->parentWidget();
        if (QApplication::platformName() == "windows") {
            const auto handle = reinterpret_cast<HWND>(box.winId());
            RECT native{};
            expect(GetWindowRect(handle, &native) &&
                   WindowFromPoint({(native.left + native.right) / 2, native.top + qRound(2 * box.devicePixelRatioF())}) == handle,
                   "the transparent pin frame did not receive clicks on its border");
        }
        const auto before = box.mapToGlobal(box.rect().bottomRight());
        const auto before_font = input->font().pixelSize();
        drag_widget(box, {2, 2}, {-15, -12});
        const auto fixed_corner = box.mapToGlobal(box.rect().bottomRight());
        expect(input->font().pixelSize() > before_font && (fixed_corner - before).manhattanLength() <= 2 &&
               input->isVisible(), "the top-left handle did not resize the text around the lower-right corner");
        panel_button(*toolbar, QStringLiteral("完成编辑"))->click();
        const auto frame = pin->grab().toImage();
        expect(has_text_ink(frame, frame.rect(), purple), "the pin did not show committed text in the selected color");
        expect(!input->isVisible(), "finishing a pinned edit left the text input visible");
    }
}

void test_clear_pinned_images() {
    DesktopApp desktop;
    QAction *clear = nullptr;
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *menu = qobject_cast<QMenu *>(widget)) {
            for (auto *action : menu->actions()) {
                if (action->text() == QStringLiteral("清除全部贴图")) {
                    clear = action;
                }
            }
        }
    }
    expect(clear && clear->isEnabled(), "the tray menu is missing the clear pins action");
    clear->trigger();

    const auto center = QApplication::primaryScreen()->availableGeometry().center();
    QImage image(180, 120, QImage::Format_RGB32);
    image.fill(Qt::blue);
    pin_desktop_image(image, center - QPoint(50, 50));
    pin_desktop_image(image, center + QPoint(50, 50));

    QList<QPointer<QWidget>> pins;
    for (auto *window : QApplication::topLevelWidgets()) {
        if (window->isVisible() && window->windowTitle() == QStringLiteral("AkOCR 贴图")) {
            pins.append(QPointer<QWidget>(window));
        }
    }
    expect(pins.size() == 2, "the tray test could not open two pins");
    expect(trigger_pin_action(*pins.front(), QStringLiteral("编辑")), "could not enter pin annotation");
    auto *toolbar = pins.front()->findChild<QWidget *>("pinAnnotationToolbar");
    expect(toolbar && toolbar->isVisible(), "pin annotation toolbar did not open");
    const QPointer<QWidget> annotation_toolbar(toolbar);
    QWidget other;
    other.setWindowTitle(QStringLiteral("AkOCR 贴图"));
    other.show();
    clear->trigger();
    expect(std::none_of(pins.begin(), pins.end(), [](const auto &pin) { return pin && pin->isVisible(); }),
           "the tray action left a pin visible");
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    expect(!pins.front() && !pins.back() && !annotation_toolbar, "the tray action did not dispose of the pins and toolbar");
    expect(other.isVisible(), "the tray action closed a regular window");
}

void test_pinned_image_controls(bool verify_screen = false) {
    POINT original_cursor{};
    GetPhysicalCursorPos(&original_cursor);
    const auto restore_cursor = qScopeGuard([&] { SetPhysicalCursorPos(original_cursor.x, original_cursor.y); });
    const QColor image_color(248, 70, 155);
    QImage image(150, 100, QImage::Format_RGB32);
    image.fill(image_color);
    auto window = open_pin(image);
    const auto native_geometry_error = [&]() -> QString {
        if (QApplication::platformName() != "windows") {
            return {};
        }
        const auto handle = reinterpret_cast<HWND>(window->winId());
        RECT bounds{};
        if (!(GetWindowLongPtrW(handle, GWL_EXSTYLE) & WS_EX_LAYERED) || !GetWindowRect(handle, &bounds)) {
            return QStringLiteral("the native pin is not a layered window");
        }
        const auto ratio = window->devicePixelRatioF();
        const auto pixels = (QSizeF(window->size()) * ratio).toSize();
        const QSize native_size(bounds.right - bounds.left, bounds.bottom - bounds.top);
        if (qAbs(native_size.width() - pixels.width()) > 1 || qAbs(native_size.height() - pixels.height()) > 1) {
            return QString("native pin is %1 × %2 px but Qt expects %3 × %4 px at scale %5")
                .arg(native_size.width()).arg(native_size.height()).arg(pixels.width()).arg(pixels.height()).arg(ratio);
        }
        const auto origin = window->screen()->geometry().topLeft();
        const auto position = origin + (window->geometry().topLeft() - origin) * ratio;
        if (qAbs(position.x() - bounds.left) > 1 || qAbs(position.y() - bounds.top) > 1) {
            return QStringLiteral("the native pin moved away from its Qt position while zooming");
        }
        return {};
    };
    QApplication::processEvents();
    const auto initial_error = native_geometry_error();
    expect(initial_error.isEmpty(), qPrintable(initial_error));
    expect(window->cursor().shape() == Qt::ArrowCursor, "a pin did not use an arrow cursor while idle");
    const auto initial = window->contentsRect();
    const auto padding = initial.topLeft();
    const auto focus = initial.topLeft() + QPoint(initial.width() / 4, initial.height() / 2);
    auto mouse = window->mapToGlobal(focus);
    const auto scroll = [&](int delta) {
        QWheelEvent wheel(window->mapFromGlobal(mouse), mouse, QPoint(), QPoint(0, delta), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(window.get(), &wheel);
    };
    const auto wait_for_size = [&](const QSize &target, const QRect *stable_canvas = nullptr) {
        const auto from = window->contentsRect().size();
        bool saw_intermediate = false;
        bool canvas_stayed_fixed = true;
        bool previous_pixels_cleared = false;
        QString geometry_error;
        const auto settled = [&] {
            return window->contentsRect().size() == target && window->rect().adjusted(padding.x(), padding.y(),
                         -padding.x(), -padding.y()) == window->contentsRect();
        };
        if (!settled()) {
            QEventLoop loop;
            QTimer poll;
            QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
                geometry_error = native_geometry_error();
                if (!geometry_error.isEmpty() || settled()) {
                    loop.quit();
                } else if (window->contentsRect().size() != from) {
                    saw_intermediate = true;
                    if (stable_canvas) {
                        canvas_stayed_fixed &= window->geometry() == *stable_canvas;
                        const auto old_pixel = QRect(padding, from).bottomRight() - QPoint(1, 1);
                        if (!previous_pixels_cleared && !window->contentsRect()
                            .adjusted(-padding.x(), -padding.y(), padding.x(), padding.y()).contains(old_pixel)) {
                            const auto frame = window->grab();
                            const auto sample = (QPointF(old_pixel) * frame.devicePixelRatio()).toPoint();
                            previous_pixels_cleared = frame.toImage().pixelColor(sample).alpha() == 0;
                        }
                    }
                }
            });
            poll.start(5);
            QTimer::singleShot(1200, &loop, &QEventLoop::quit);
            loop.exec();
        }
        expect(geometry_error.isEmpty(), qPrintable(geometry_error));
        expect(settled(), "pin zoom did not settle at the requested size");
        if (stable_canvas) {
            expect(canvas_stayed_fixed && previous_pixels_cleared,
                   "zooming out moved the native canvas or left content from the previous frame");
        }
        return saw_intermediate;
    };

    scroll(120);
    scroll(120);
    expect(window->contentsRect() == initial, "wheel events resized the pin immediately");
    QTimer::singleShot(45, window.get(), [&] { scroll(240); });
    expect(wait_for_size((QSizeF(initial.size()) * 2.0736).toSize()), "pin zoom skipped all intermediate sizes");
    const auto enlarged = window->contentsRect();
    expect(enlarged.topLeft() == padding, "zooming changed the glow width");
    const auto focus_offset = focus - padding;
    const QPoint scaled_focus(qRound(focus_offset.x() * double(enlarged.width()) / initial.width()),
                              qRound(focus_offset.y() * double(enlarged.height()) / initial.height()));
    expect((window->mapToGlobal(padding + scaled_focus) - mouse).manhattanLength() <= 2,
           "zoom moved the image point under the mouse");

    const auto check_screen = [&] {
        if (!verify_screen || QApplication::platformName() != "windows") {
            return;
        }
        // Let the compositor display the latest frame before sampling the desktop.
        QEventLoop loop;
        QTimer::singleShot(50, &loop, &QEventLoop::quit);
        loop.exec();
        auto *screen = window->screen();
        const auto region = window->contentsRect().translated(window->pos() - screen->geometry().topLeft());
        const auto frame = screen->grabWindow(0, region.x(), region.y(), region.width(), region.height()).toImage();
        expect(!frame.isNull(), "cannot capture the pin on the desktop");
        for (const auto &sample : {QPointF(0.1, 0.1), QPointF(0.9, 0.1), QPointF(0.1, 0.9), QPointF(0.9, 0.9)}) {
            expect(frame.pixelColor(qRound(sample.x() * frame.width()), qRound(sample.y() * frame.height())) == image_color,
                   "the compositor clipped part of the enlarged pin");
        }
    };
    check_screen();
    for (const auto &movement : {QPoint(37, 23), QPoint(-18, 14)}) {
        const auto before_drag = window->geometry();
        const auto from = enlarged.center();
        const auto to = from + movement;
        place_test_cursor(native_client_point(*window, from));
        const QPointF press_global = QCursor::pos();
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(window->mapFromGlobal(press_global)), press_global,
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(window.get(), &press);
        expect(window->cursor().shape() == Qt::ArrowCursor, "pressing the pin changed the arrow cursor");
        place_test_cursor(native_client_point(*window, to));
        const QPointF destination = QCursor::pos();
        QMouseEvent move(QEvent::MouseMove, QPointF(window->mapFromGlobal(destination)), destination, Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(window.get(), &move);
        QApplication::processEvents();
        expect(window->cursor().shape() == Qt::ArrowCursor, "moving the pin changed the arrow cursor");
        QMouseEvent release(QEvent::MouseButtonRelease, window->mapFromGlobal(destination), destination, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(window.get(), &release);
        expect((window->geometry().topLeft() - before_drag.topLeft() - movement).manhattanLength() <= 2 &&
               window->size() == before_drag.size() && window->contentsRect() == enlarged,
               "dragging an enlarged pin changed its size or moved it away from the mouse");
        expect(window->cursor().shape() == Qt::ArrowCursor, "releasing a dragged pin changed the arrow cursor");
        const auto drag_error = native_geometry_error();
        expect(drag_error.isEmpty(), qPrintable(drag_error));
        check_screen();
        mouse = window->mapToGlobal(from);
    }

    const auto enlarged_canvas = window->geometry();
    scroll(-480);
    expect(wait_for_size(initial.size(), &enlarged_canvas), "zooming out skipped the intermediate frames");
    scroll(-12000);
    const double minimum = qMin(1.0, 24.0 / qMax(initial.width(), initial.height()));
    wait_for_size((QSizeF(initial.size()) * minimum).toSize().expandedTo(QSize(1, 1)));
    const auto smallest = window->contentsRect().size();
    expect(smallest.isValid() && smallest.width() < initial.width(), "zooming out did not keep the image usable");
    scroll(-120);
    expect(window->contentsRect().size() == smallest, "scrolling past the lower limit changed the image size");

    window->setAttribute(Qt::WA_DeleteOnClose, false);
    const QPoint center = window->contentsRect().center();
    QMouseEvent double_click(QEvent::MouseButtonDblClick, center, window->mapToGlobal(center), Qt::LeftButton,
                             Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window.get(), &double_click);
    expect(!window->isVisible(), "left double-click did not close the pin");
}

void test_pinned_image_annotation(bool verify_screen = false) {
    POINT original_cursor{};
    GetPhysicalCursorPos(&original_cursor);
    const auto restore_cursor = qScopeGuard([&] { SetPhysicalCursorPos(original_cursor.x, original_cursor.y); });
    QImage image(240, 180, QImage::Format_RGB32);
    image.fill(Qt::white);
    auto pin = open_pin(image);
    const auto initial_size = pin->contentsRect().size();
    const QPoint cursor = pin->contentsRect().center();
    QWheelEvent wheel(cursor, pin->mapToGlobal(cursor), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(pin.get(), &wheel);
    const auto wait = [](int millis) {
        QEventLoop loop;
        QTimer::singleShot(millis, &loop, &QEventLoop::quit);
        loop.exec();
    };
    wait(450);
    const auto pin_bounds = pin->geometry();
    const auto content = pin->contentsRect();
    expect(content.width() > initial_size.width(), "the pin did not enlarge before annotation");

    expect(trigger_pin_action(*pin, QStringLiteral("编辑")), "the pin menu did not offer annotation");
    QPointer<QWidget> canvas = pin->findChild<QWidget *>("annotationCanvas");
    auto *toolbar = pin->findChild<QWidget *>("pinAnnotationToolbar");
    expect(canvas && toolbar && canvas->isVisible() && toolbar->isVisible() && canvas->window() == pin.get(),
           "annotation did not open on the pin itself");
    expect(!toolbar->frameGeometry().intersects(pin->frameGeometry()), "the annotation toolbar covered the pin or its glow");
    expect(canvas->size() == content.size() && canvas->mapToGlobal(QPoint()) == pin->mapToGlobal(content.topLeft()),
           "the inline annotation canvas did not line up with the enlarged pin");

    constexpr int line_width = 12;
    auto *slider = toolbar->findChild<QSlider *>("annotationWidth");
    expect(slider, "the pin annotation toolbar has no width control");
    slider->setValue(line_width);
    const auto sample = content.center();
    const QColor ink("#e14346");
    const auto check_pixel = [&](const QColor &expected) {
        if (verify_screen && QApplication::platformName() == "windows") {
            wait(50);
            auto *screen = pin->screen();
            const auto region = content.translated(pin->pos() - screen->geometry().topLeft());
            const auto frame = screen->grabWindow(0, region.x(), region.y(), region.width(), region.height());
            expect(!frame.isNull(), "could not sample the pin on the desktop");
            const auto actual = frame.toImage().pixelColor((sample - content.topLeft()) * frame.devicePixelRatio());
            if (actual != expected) {
                RECT native{};
                GetWindowRect(reinterpret_cast<HWND>(pin->winId()), &native);
                throw std::runtime_error(QString("the Windows pin displayed %1 instead of %2 at (%3, %4), native size %5 × %6")
                    .arg(actual.name(), expected.name()).arg(region.x()).arg(region.y()).arg(native.right - native.left)
                    .arg(native.bottom - native.top).toStdString());
            }
        } else {
            const bool editing = canvas && canvas->isVisible();
            const auto frame = editing ? canvas->grab() : pin->grab();
            const auto point = editing ? sample - content.topLeft() : sample;
            expect(frame.toImage().pixelColor(point * frame.devicePixelRatio()) == expected,
                   "the pin did not render its latest annotation");
        }
    };
    const auto y = sample.y() - content.top();
    drag_widget(*canvas, {canvas->width() / 4, y}, {canvas->width() * 3 / 4, y});
    expect(pin->geometry() == pin_bounds, "drawing moved the pin");
    check_pixel(ink);
    panel_button(*toolbar, QStringLiteral("撤销"))->click();
    check_pixel(Qt::white);
    panel_button(*toolbar, QStringLiteral("重做"))->click();
    check_pixel(ink);
    panel_button(*toolbar, QStringLiteral("橡皮擦"))->click();
    const QPoint eraser_point(sample - content.topLeft());
    drag_widget(*canvas, eraser_point, eraser_point);
    check_pixel(Qt::white);
    panel_button(*toolbar, QStringLiteral("撤销"))->click();
    check_pixel(ink);
    panel_button(*toolbar, QStringLiteral("完成编辑"))->click();
    expect(pin->isVisible() && !toolbar->isVisible() && pin->geometry() == pin_bounds, "finishing changed or closed the pin");
    expect(pin->cursor().shape() == Qt::ArrowCursor, "finishing the pin edit did not restore the arrow cursor");
    check_pixel(ink);

    expect(trigger_pin_action(*pin, QStringLiteral("复制")), "the pin menu did not offer copy");
    const auto copied = QApplication::clipboard()->image();
    expect(copied.size() == image.size() && copied.pixelColor(image.width() / 2, image.height() / 2) == ink,
           "copying the edited pin did not preserve the annotation and source resolution");

    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    expect(trigger_pin_action(*pin, QStringLiteral("编辑")), "the pin menu did not reopen annotation");
    canvas = pin->findChild<QWidget *>("annotationCanvas");
    toolbar = pin->findChild<QWidget *>("pinAnnotationToolbar");
    expect(canvas && toolbar && canvas->isVisible() && toolbar->isVisible(), "the pin could not reopen annotation");
    drag_widget(*canvas, {canvas->width() / 4, y / 2}, {canvas->width() * 3 / 4, y / 2});
    panel_button(*toolbar, QStringLiteral("取消"))->click();
    expect(!toolbar->isVisible() && pin->isVisible(), "cancelling annotation closed the pin or left the toolbar visible");
    expect(trigger_pin_action(*pin, QStringLiteral("复制")), "the pin menu did not offer copy after cancelling annotation");
    expect(QApplication::clipboard()->image() == copied, "cancelling annotation modified the edited pin");
    const QPoint offset(21, 17);
    drag_pin_with_cursor(*pin, sample, sample + offset);
    expect((pin->geometry().topLeft() - pin_bounds.topLeft() - offset).manhattanLength() <= 2 &&
           pin->geometry().size() == pin_bounds.size(), "the pin did not return to drag mode");
    check_pixel(ink);

    const QPoint zoom_center = pin->contentsRect().center();
    QWheelEvent enlarge(zoom_center, pin->mapToGlobal(zoom_center), QPoint(), QPoint(0, 12000), Qt::NoButton,
                        Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(pin.get(), &enlarge);
    wait(500);
    const auto expanded = pin->geometry();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    expect(trigger_pin_action(*pin, QStringLiteral("编辑")), "the pin menu did not offer annotation on the expanded image");
    toolbar = pin->findChild<QWidget *>("pinAnnotationToolbar");
    expect(toolbar && toolbar->isVisible() && !toolbar->frameGeometry().intersects(pin->frameGeometry()),
           "the annotation toolbar overlapped the expanded pin");
    panel_button(*toolbar, QStringLiteral("取消"))->click();
    expect(pin->geometry() == expanded, "the pin did not restore its bounds after leaving annotation");
}

void test_pinned_image_glow() {
    auto settings = DesktopSettings::load();
    expect(settings.pin_image_glow, "pinned-image glow was disabled by default");
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(settings, jobs);
    auto *checkbox = dialog.findChild<QCheckBox *>("pinImageGlow");
    expect(checkbox && checkbox->isChecked(), "pinned-image glow setting is missing");

    QImage image(100, 80, QImage::Format_RGB32);
    image.fill(Qt::white);
    auto window = open_pin(image);
    const auto content = window->contentsRect();
    expect(content.left() > 0, "pinned image has no margin for the glow");
    QImage rendered(window->size(), QImage::Format_ARGB32_Premultiplied);
    rendered.fill(Qt::transparent);
    window->render(&rendered, QPoint(), QRegion(), QWidget::DrawChildren);
    const auto inner_edge = rendered.pixelColor(content.left() - 1, content.center().y());
    const auto outer_edge = rendered.pixelColor(0, content.center().y());
    expect(inner_edge.blue() > inner_edge.red() && inner_edge.alpha() > outer_edge.alpha(), "glow did not fade outward");
    expect(rendered.pixelColor(content.topLeft()) == QColor(Qt::white), "glow covered the image pixels");

    const auto image_position = window->mapToGlobal(content.topLeft());
    expect(trigger_pin_action(*window, QStringLiteral("关闭描边")) && window->contentsMargins() == QMargins(),
           "the pin menu did not turn off the default outline");
    expect(window->size() == content.size() && window->mapToGlobal(QPoint()) == image_position,
           "removing the outline moved or resized the pinned image");
    expect(trigger_pin_action(*window, QStringLiteral("开启描边")) && window->contentsRect() == content &&
           window->mapToGlobal(content.topLeft()) == image_position, "restoring the outline changed the image frame");
    expect(DesktopSettings::load().pin_image_glow, "the pin menu changed the default outline setting");

    checkbox->setChecked(false);
    dialog.preferences().save();
    expect(!DesktopSettings::load().pin_image_glow, "glow setting was not saved");
    set_pinned_image_glow(false);
    expect(window->contentsRect() == window->rect() && window->size() == content.size() &&
           window->mapToGlobal(QPoint()) == image_position, "disabling glow changed the position or size of the pinned image");
    window.reset();
    auto without_glow = open_pin(image);
    expect(without_glow->contentsMargins() == QMargins(), "new pin ignored the saved glow setting");
    expect(trigger_pin_action(*without_glow, QStringLiteral("开启描边")) &&
           without_glow->contentsMargins() != QMargins(), "the pin menu did not offer an outline when disabled by default");
    expect(!DesktopSettings::load().pin_image_glow, "enabling a pin outline changed the default setting");
}

QRect native_screen_rect(const QScreen *screen) {
    return {screen->geometry().topLeft(), (QSizeF(screen->geometry().size()) * screen->devicePixelRatio()).toSize()};
}

void test_pinned_image_drag_across_screens() {
    if (QApplication::platformName() != "windows" || QApplication::screens().size() < 2) {
        return;
    }
    auto *primary = QApplication::primaryScreen();
    const auto primary_native = native_screen_rect(primary);
    QScreen *neighbor = nullptr;
    // 找一块与主屏左右相接的屏幕，模拟鼠标跨过屏幕边界拖动贴图。
    bool neighbor_on_the_right = true;
    for (auto *screen : QApplication::screens()) {
        if (screen == primary) {
            continue;
        }
        const auto native = native_screen_rect(screen);
        const bool vertical_overlap = native.top() <= primary_native.bottom() && native.bottom() >= primary_native.top();
        if (vertical_overlap && qAbs(native.left() - (primary_native.right() + 1)) <= 1) {
            neighbor = screen;
            neighbor_on_the_right = true;
            break;
        }
        if (vertical_overlap && qAbs(native.right() + 1 - primary_native.left()) <= 1) {
            neighbor = screen;
            neighbor_on_the_right = false;
            break;
        }
    }
    if (!neighbor) {
        return;
    }

    POINT original_cursor{};
    expect(GetPhysicalCursorPos(&original_cursor), "could not read the cursor position");
    const auto restore_cursor = qScopeGuard([&] { SetPhysicalCursorPos(original_cursor.x, original_cursor.y); });

    QImage image(120, 80, QImage::Format_RGB32);
    image.fill(Qt::blue);
    auto pin = open_pin(image);
    pin->setAttribute(Qt::WA_DeleteOnClose, false);
    const auto area = primary->availableGeometry();
    const auto anchor = neighbor_on_the_right
        ? QPoint(primary->geometry().right() - 150, area.top() + area.height() / 2)
        : QPoint(primary->geometry().left() + 100, area.top() + area.height() / 2);
    pin->move(anchor);
    QApplication::processEvents();
    expect(pin->screen() == primary, "the pin fixture did not start on the primary screen");

    const auto native_bounds = [&] {
        RECT bounds{};
        GetWindowRect(reinterpret_cast<HWND>(pin->winId()), &bounds);
        return QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
    };
    const QRect start = native_bounds();
    const QPoint start_cursor = start.center();
    place_test_cursor(start_cursor);

    const auto send_mouse = [&](QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
        const QPoint global = QCursor::pos();
        QMouseEvent event(type, QPointF(pin->mapFromGlobal(global)), QPointF(global), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(pin.get(), &event);
    };
    send_mouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);

    const int toward_neighbor = neighbor_on_the_right ? 1 : -1;
    const int boundary = neighbor_on_the_right ? primary_native.right() + 1 : primary_native.left();
    const int target_distance = toward_neighbor * (boundary + toward_neighbor * 180 - start_cursor.x());
    constexpr int step = 8;
    const auto check_position = [&](int distance) {
        const QRect actual = native_bounds();
        const QPoint expected_center = start.center() + QPoint(distance, 0);
        if (qAbs(actual.center().x() - expected_center.x()) > 1 || qAbs(actual.center().y() - expected_center.y()) > 1) {
            throw std::runtime_error(QString("the pin lost the pointer at native x=%1: expected center (%2, %3), got (%4, %5)")
                .arg(start_cursor.x() + distance).arg(expected_center.x()).arg(expected_center.y())
                .arg(actual.center().x()).arg(actual.center().y()).toStdString());
        }
    };
    const int max_distance = (target_distance / step) * step;
    for (int magnitude = step; magnitude <= max_distance; magnitude += step) {
        const int distance = toward_neighbor * magnitude;
        place_test_cursor(start_cursor + QPoint(distance, 0));
        send_mouse(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
        check_position(distance);
    }
    expect(pin->screen() == neighbor, "the pin did not follow the pointer to the neighboring screen");
    const double scale = neighbor->devicePixelRatio() / primary->devicePixelRatio();
    const QSize expected_size(qRound(start.width() * scale), qRound(start.height() * scale));
    expect(qAbs(native_bounds().width() - expected_size.width()) <= 1 &&
           qAbs(native_bounds().height() - expected_size.height()) <= 1,
           qPrintable(QString("dragging to the neighboring screen gave the pin the wrong size: expected %1 × %2, got %3 × %4")
                          .arg(expected_size.width()).arg(expected_size.height())
                          .arg(native_bounds().width()).arg(native_bounds().height())));

    for (int magnitude = max_distance - step; magnitude >= 0; magnitude -= step) {
        const int distance = toward_neighbor * magnitude;
        place_test_cursor(start_cursor + QPoint(distance, 0));
        send_mouse(QEvent::MouseMove, Qt::NoButton, Qt::LeftButton);
        QApplication::processEvents();
        check_position(distance);
    }
    send_mouse(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
}

bool test_text_zoom(QPlainTextEdit &editor, Qt::KeyboardModifiers modifiers) {
    const auto scroll = [&editor, modifiers](int delta) {
        const auto point = editor.viewport()->rect().center();
        QWheelEvent wheel(point, editor.viewport()->mapToGlobal(point), QPoint(), QPoint(0, delta),
                          Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QApplication::sendEvent(editor.viewport(), &wheel);
    };
    const auto point_size = [&editor] { return editor.document()->defaultFont().pointSizeF(); };
    const auto text = editor.toPlainText();
    const auto initial = point_size();
    scroll(60);
    const bool waited_for_step = point_size() == initial;
    scroll(60);
    const bool enlarged = point_size() > initial;
    scroll(-120);
    return waited_for_step && enlarged && point_size() == initial && editor.toPlainText() == text;
}

void test_capture_task_feedback() {
    const QTemporaryDir directory;
    expect(directory.isValid(), "cannot isolate a failing screenshot job");
    const auto settings = DesktopSettings::load();
    const auto configured = task_fixture_settings(directory);
    DesktopApp desktop;
    QPointer<QDialog> previous;
    for (const auto task : {DesktopTask::recognize, DesktopTask::translate_text, DesktopTask::translate_image}) {
        auto missing_model = configured;
        missing_model.detector.clear();
        missing_model.save();
        const auto action = task == DesktopTask::recognize ? QStringLiteral("识别")
            : task == DesktopTask::translate_text ? QStringLiteral("翻译") : QStringLiteral("译图");
        const auto title = task_progress_title(task);
        desktop.capture();
        QApplication::processEvents();
        desktop.capture();

        CaptureOverlay *overlay = nullptr;
        for (auto *window : QApplication::topLevelWidgets()) {
            if (auto *capture = qobject_cast<CaptureOverlay *>(window); capture && capture->isVisible()) {
                if (capture->screen() == QApplication::primaryScreen()) {
                    expect(!overlay, "opening capture twice created a second overlay on the primary display");
                    overlay = capture;
                }
            }
        }
        expect(overlay, "the desktop did not open a capture overlay");
        drag_widget(*overlay, {40, 40}, {179, 109});
        auto *panel = overlay->findChild<CapturePanel *>();
        expect(panel && panel->isVisible(), "the screenshot actions did not open");
        auto *button = panel_button(*panel, action);
        expect_disabled_hint(*button, QStringLiteral("检测模型"));
        button->click();
        expect(overlay->isVisible(), "an unavailable screenshot action closed the capture");
        configured.save();
        panel->hide();
        panel->show();
        expect(button->isEnabled(), "the screenshot action did not update when its configuration was restored");
        button->click();
        settings.save();

        QPointer<QDialog> result;
        QAction *tray_status = nullptr;
        for (auto *window : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QDialog *>(window); dialog && dialog->isVisible() &&
                dialog->windowTitle() == title && dialog->findChild<QProgressBar *>()) {
                result = dialog;
            }
            if (auto *menu = qobject_cast<QMenu *>(window)) {
                for (auto *item : menu->actions()) {
                    if (item->text() == title && item->isVisible()) {
                        tray_status = item;
                    }
                }
            }
        }
        expect(result && tray_status && !overlay->isVisible(), "the screenshot job did not show immediate progress");
        expect(!previous || result == previous, "the screenshot job did not reuse the previous result window");
        QEventLoop loop;
        QObject::connect(result, &QWidget::windowTitleChanged, &loop, &QEventLoop::quit);
        QTimer::singleShot(3000, &loop, &QEventLoop::quit);
        loop.exec();
        const auto *error = result->findChild<QPlainTextEdit *>();
        expect(result->isVisible() && !result->findChild<QProgressBar *>() && !tray_status->isVisible() && error &&
               error->toPlainText().contains("invalid-detector.onnx"),
               "the screenshot job did not clear progress and display its failure");
        previous = result;
        if (task == DesktopTask::translate_text) {
            result->showMinimized();
        }
    }
    previous->close();
}

void test_result_viewer() {
    const auto title = QStringLiteral("Test OCR result viewer");
    auto *progress = show_task_progress(DesktopTask::recognize);
    auto *pin = progress->findChild<QToolButton *>("windowPinButton");
    expect(pin && pin->isWindow() && !pin->isChecked(), "the pin occupied the result window's content area");
    const auto is_topmost = [](QWidget &window) {
        const auto hwnd = reinterpret_cast<HWND>(window.winId());
        return (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    const bool native_windows = QApplication::platformName() == "windows";
    const auto expect_clickable_pin = [&] {
        QApplication::processEvents();
        const auto handle = reinterpret_cast<HWND>(pin->winId());
        RECT bounds{};
        expect(pin->isVisible() && IsWindowVisible(handle) && GetWindowRect(handle, &bounds),
               "the title bar pin disappeared");
        const POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        expect(WindowFromPoint(center) == handle, "the pin could not be clicked at its title bar position");
    };
    if (native_windows) {
        QApplication::processEvents();
        expect(pin->isVisible(), "the result window pin was not visible");
        const auto verify_caption_position = [progress, pin] {
            const auto parent = reinterpret_cast<HWND>(progress->winId());
            const auto button = reinterpret_cast<HWND>(pin->winId());
            RECT frame{}, caption{}, pin_rect{};
            expect(GetWindowRect(parent, &frame) &&
                   SUCCEEDED(DwmGetWindowAttribute(parent, DWMWA_CAPTION_BUTTON_BOUNDS, &caption, sizeof(caption))) &&
                   GetWindowRect(button, &pin_rect) && GetWindow(button, GW_OWNER) == parent &&
                   qAbs(pin_rect.right - (frame.left + caption.left)) <= 1 &&
                   qAbs(pin_rect.top - (frame.top + caption.top)) <= 1 &&
                   qAbs(pin_rect.bottom - (frame.top + caption.bottom)) <= 1,
                   "the pin did not sit beside the system caption buttons");
        };
        verify_caption_position();
        progress->move(progress->pos() + QPoint(30, 24));
        QApplication::processEvents();
        verify_caption_position();
        const auto geometry = progress->geometry();
        pin->click();
        expect(pin->isChecked() && is_topmost(*progress) && progress->isVisible() && progress->geometry() == geometry,
               "pinning changed the result window geometry or did not bring it to the top");
        expect(is_topmost(*pin), "the pin did not become topmost with its owner");
        expect_clickable_pin();
    }
    show_result(title, QStringLiteral("OCR result\n").repeated(80), false, {}, {}, 0, progress);
    for (auto *window : QApplication::topLevelWidgets()) {
        if (window->windowTitle() == title) {
            auto *text = window->findChild<QPlainTextEdit *>();
            expect(window == progress && !window->findChild<QProgressBar *>(), "the result did not replace progress");
            expect(window->findChild<QToolButton *>("windowPinButton") == pin, "the result did not reuse the window pin");
            if (native_windows) {
                expect(pin->isChecked() && is_topmost(*window), "the result lost its pinned state");
                expect_clickable_pin();
                pin->click();
                expect(!pin->isChecked() && !is_topmost(*window) && !is_topmost(*pin) && window->isVisible(),
                       "unpinning did not restore the normal window order");
                expect_clickable_pin();
            }
            expect(text && text->isReadOnly() && test_text_zoom(*text, Qt::ControlModifier),
                   "Ctrl+wheel did not zoom the result text");
            text->verticalScrollBar()->setValue(0);
            const auto point = text->viewport()->rect().center();
            const auto size = text->document()->defaultFont().pointSizeF();
            QWheelEvent wheel(point, text->viewport()->mapToGlobal(point), QPoint(), QPoint(0, -120),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(text->viewport(), &wheel);
            expect(text->verticalScrollBar()->value() > 0 && text->document()->defaultFont().pointSizeF() == size,
                   "plain wheel did not scroll the result text at the same font size");
            window->close();
            return;
        }
    }
    throw std::runtime_error("OCR result window did not open");
}

void test_translated_result_annotation() {
    QImage original(320, 200, QImage::Format_RGB32);
    original.fill(Qt::blue);
    QImage translated(original.size(), original.format());
    translated.fill(Qt::white);
    auto *result = show_task_progress(DesktopTask::translate_image);
    show_result(QStringLiteral("翻译结果"), QStringLiteral("译文示例"), true, original, translated, 0, result);
    auto *tabs = result->findChild<QTabBar *>();
    auto *preview = result->findChild<ImagePreview *>();
    auto *annotate = panel_button(*result, QStringLiteral("编辑"));
    expect(tabs && tabs->count() == 3 && preview && annotate->isEnabled(), "the translated result did not offer annotation");

    annotate->click();
    auto *editor = QApplication::activeModalWidget();
    auto *canvas = editor ? editor->findChild<QWidget *>("annotationCanvas") : nullptr;
    expect(canvas, "the translated result did not open the annotation tools");
    const auto center = canvas->rect().center();
    drag_widget(*canvas, center - QPoint(30, 0), center + QPoint(30, 0));
    panel_button(*editor, QStringLiteral("完成编辑"))->click();
    const auto edited = preview->image();
    const auto sample = edited.rect().center();
    expect(edited.size() == translated.size() && edited.pixelColor(sample) != Qt::white,
           "finishing annotation did not update the translated preview");

    tabs->setCurrentIndex(1);
    expect(!annotate->isEnabled() && preview->image() == original, "annotation changed the original image or was offered on its tab");
    tabs->setCurrentIndex(2);
    expect(!annotate->isEnabled(), "the transcript offered image annotation");
    tabs->setCurrentIndex(0);
    expect(annotate->isEnabled() && preview->image() == edited, "switching tabs discarded the annotation");
    panel_button(*result, QStringLiteral("复制当前项"))->click();
    const auto copied = QApplication::clipboard()->image();
    expect(copied.size() == edited.size() && copied.pixelColor(sample) == edited.pixelColor(sample),
           "copying the translated result omitted the annotation");
    result->close();
}

QAction *tray_settings_action() {
    for (auto *widget : QApplication::topLevelWidgets()) {
        if (auto *menu = qobject_cast<QMenu *>(widget)) {
            for (auto *action : menu->actions()) {
                if (action->text() == QStringLiteral("设置…")) {
                    return action;
                }
            }
        }
    }
    return nullptr;
}

void test_restore_settings_from_tray() {
    DesktopApp desktop;
    auto *settings_action = tray_settings_action();
    expect(settings_action, "the settings action is missing from the tray menu");

    bool restored = false;
    bool activated = false;
    QTimer::singleShot(0, &desktop, [&] {
        auto *settings = qobject_cast<DesktopSettingsDialog *>(QApplication::activeModalWidget());
        if (!settings) {
            return;
        }
        settings->showMinimized();
        QApplication::processEvents();
        const bool was_minimized = settings->isMinimized();
        settings_action->trigger();
        QApplication::processEvents();
        restored = was_minimized && settings->isVisible() && !settings->isMinimized() &&
            QApplication::activeModalWidget() == settings;
        activated = settings->isActiveWindow();
        settings->reject();
    });
    settings_action->trigger();
    expect(restored, "the tray did not restore the existing minimized settings window");
    expect(activated, "the restored settings window did not become active");
}

void test_settings_save_feedback() {
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(DesktopSettings::load(), jobs);
    auto *buttons = dialog.findChild<QDialogButtonBox *>();
    auto *feedback = dialog.findChild<QLabel *>("settingsSaveFeedback");
    bool saved = false;
    QObject::connect(&dialog, &DesktopSettingsDialog::save_requested, &dialog, [&](bool start_service) {
        saved = !start_service;
        dialog.show_saved();
    });
    expect(buttons && feedback && feedback->isHidden(), "the settings save feedback is missing");
    dialog.show();
    buttons->button(QDialogButtonBox::Save)->click();
    QApplication::processEvents();
    expect(saved && dialog.isVisible() && feedback->isVisible() &&
           feedback->text() == QStringLiteral("已保存"),
           "saving settings closed the window or omitted the saved confirmation");
    buttons->button(QDialogButtonBox::Cancel)->click();
    expect(dialog.isHidden(), "cancel did not close the settings window after saving");
}

void test_desktop_theme() {
    constexpr auto setting_key = "global/color_scheme";
    QSettings saved;
    const auto previous = saved.value(setting_key);
    saved.remove(setting_key);
    auto &theme = DesktopTheme::instance();
    theme.apply(Qt::ColorScheme::Unknown);
    const auto restore = qScopeGuard([&] {
        if (previous.isValid()) {
            saved.setValue(setting_key, previous);
        } else {
            saved.remove(setting_key);
        }
        theme.apply(DesktopSettings::load().color_scheme);
    });

    const auto preferences = DesktopSettings::load();
    expect(preferences.color_scheme == Qt::ColorScheme::Unknown, "a new installation did not follow the system");
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(preferences, jobs);
    auto *combo = dialog.findChild<QComboBox *>("desktopColorScheme");
    auto *navigation = dialog.findChild<QListWidget *>("settingsNavigation");
    dialog.focus_startup();
    expect(combo && navigation && navigation->currentItem() && navigation->currentItem()->text() == QStringLiteral("全局设置") &&
           !combo->isEditable() && combo->count() == 3 && combo->currentText() == QStringLiteral("随系统") &&
           combo->itemText(1) == QStringLiteral("亮色") && combo->itemText(2) == QStringLiteral("暗色"),
           "the global theme menu did not offer the three color schemes");

    ImageSelectionWindow workbench;
    DesktopToolbar toolbar(nullptr);
    const auto header_color = [&] {
        return workbench.grab().toImage().pixelColor(1, 1);
    };
    const auto system_header = header_color();
    const auto system_palette = QApplication::palette();
    for (const auto scheme : {Qt::ColorScheme::Dark, Qt::ColorScheme::Light}) {
        combo->setCurrentIndex(combo->findData(static_cast<int>(scheme)));
        const auto selected = dialog.preferences();
        expect(selected.color_scheme == scheme, "the selected theme did not reach desktop preferences");
        expect(DesktopSettings::load().color_scheme != scheme, "the theme was written before saving");
        selected.save();
        theme.apply(selected.color_scheme);
        QApplication::processEvents();
        const bool dark = scheme == Qt::ColorScheme::Dark;
        expect(DesktopSettings::load().color_scheme == scheme && theme.uses_dark_colors(workbench) == dark &&
               header_color() == QColor(dark ? "#222b3e" : "#f7f8fc") &&
               toolbar.styleSheet().contains(dark ? "#1b2232" : "#f9fafc") &&
               (dialog.palette().color(QPalette::Window).lightness() < 128) == dark,
               "the saved theme did not update the open desktop surfaces");
    }

    theme.apply(Qt::ColorScheme::Dark);
    {
        DesktopApp desktop;
        expect(!theme.uses_dark_colors(workbench), "desktop startup did not apply the persisted light theme");
        auto *settings_action = tray_settings_action();
        expect(settings_action, "the settings action is missing from the tray menu");
        for (const bool close_window : {false, true}) {
            bool previewed = false;
            QTimer::singleShot(0, &desktop, [&] {
                auto *settings = qobject_cast<DesktopSettingsDialog *>(QApplication::activeModalWidget());
                if (!settings) {
                    return;
                }
                auto *options = settings->findChild<QComboBox *>("desktopColorScheme");
                auto *pages = settings->findChild<QStackedWidget *>("settingsPages");
                auto *buttons = settings->findChild<QDialogButtonBox *>();
                if (!options || !pages || !buttons) {
                    settings->reject();
                    return;
                }
                settings->focus_startup();
                const auto preview_matches = [&](Qt::ColorScheme scheme) {
                    options->setCurrentIndex(options->findData(static_cast<int>(scheme)));
                    QApplication::processEvents();
                    options->showPopup();
                    QApplication::processEvents();
                    const bool dark = scheme == Qt::ColorScheme::Dark;
                    const auto surface = settings->grab().toImage().pixelColor(5, 5);
                    const auto palette = options->view()->palette();
                    const bool matches = (surface.lightness() < 128) == dark &&
                        (pages->palette().color(QPalette::Base).lightness() < 128) == dark &&
                        (palette.color(QPalette::Base).lightness() < 128) == dark &&
                        (palette.color(QPalette::Text).lightness() >= 128) == dark &&
                        header_color() == QColor(dark ? "#222b3e" : "#f7f8fc");
                    options->hidePopup();
                    return matches;
                };
                previewed = preview_matches(Qt::ColorScheme::Dark) && preview_matches(Qt::ColorScheme::Light) &&
                            preview_matches(Qt::ColorScheme::Dark) &&
                            DesktopSettings::load().color_scheme == Qt::ColorScheme::Light;
                if (close_window) {
                    settings->close();
                } else {
                    buttons->button(QDialogButtonBox::Cancel)->click();
                }
            });
            settings_action->trigger();
            expect(previewed, "the settings dialog did not preview the theme before saving");
            expect(header_color() == QColor("#f7f8fc") && DesktopSettings::load().color_scheme == Qt::ColorScheme::Light,
                   "dismissing settings did not restore the saved theme");
        }
    }
    DesktopSettingsDialog reopened(DesktopSettings::load(), jobs);
    auto *restored = reopened.findChild<QComboBox *>("desktopColorScheme");
    expect(restored && restored->currentText() == QStringLiteral("亮色"), "reopening settings lost the theme choice");
    restored->setCurrentIndex(restored->findData(static_cast<int>(Qt::ColorScheme::Unknown)));
    reopened.preferences().save();
    theme.apply(DesktopSettings::load().color_scheme);
    QApplication::processEvents();
    expect(DesktopSettings::load().color_scheme == Qt::ColorScheme::Unknown &&
           header_color() == system_header && QApplication::palette() == system_palette,
           "following the system did not restore the Windows theme");

    saved.setValue(setting_key, 99);
    expect(DesktopSettings::load().color_scheme == Qt::ColorScheme::Unknown, "an unknown theme did not fall back to the system");
}

void test_theme_surfaces() {
    auto &theme = DesktopTheme::instance();
    const auto previous = DesktopSettings::load().color_scheme;
    const auto restore = qScopeGuard([&] { theme.apply(previous); });
    QImage screenshot(420, 300, QImage::Format_RGB32);
    screenshot.fill(Qt::white);

    auto *screen = QApplication::primaryScreen();
    expect(screen, "the global theme test needs a screen");
    CaptureOverlay capture(*screen, screenshot, CaptureColorFormat::rgb);
    capture.setAttribute(Qt::WA_DeleteOnClose, false);
    capture.resize(screenshot.size());
    capture.show();
    const QPoint hover(120, 95);
    QMouseEvent move(QEvent::MouseMove, hover, capture.mapToGlobal(hover), Qt::NoButton,
                     Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&capture, &move);
    auto *picker = capture.findChild<QWidget *>("captureColorPicker");
    expect(picker && picker->isVisible(), "the capture color preview did not open");

    QWidget owner;
    owner.show();
    open_annotation_window(screenshot, &owner, [](QImage) {});
    auto *canvas = owner.findChild<QWidget *>("annotationCanvas");
    auto *edit_toolbar = owner.findChild<QWidget *>("imageEditToolbar");
    expect(canvas && edit_toolbar, "the annotation editor did not open");

    ImageSelectionWindow workbench;
    workbench.show();
    auto *preview = workbench.findChild<ImagePreview *>();
    expect(preview, "the workbench preview is missing");
    for (const auto scheme : {Qt::ColorScheme::Dark, Qt::ColorScheme::Light}) {
        theme.apply(scheme);
        QApplication::processEvents();
        const bool dark = scheme == Qt::ColorScheme::Dark;
        const auto colors = theme.colors(*picker);
        const auto canvas_pixel = canvas->grab().toImage().pixelColor(0, 0);
        const auto preview_pixel = preview->grab().toImage().pixelColor(16, 16);
        expect(canvas_pixel == colors.canvas, "the annotation canvas did not follow the selected theme");
        if (preview_pixel != theme.colors(*preview).preview_canvas) {
            QTextStream(stderr) << "preview " << preview_pixel.name() << " expected "
                                << theme.colors(*preview).preview_canvas.name() << " scheme " << static_cast<int>(scheme)
                                << " size " << preview->width() << "x" << preview->height() << Qt::endl;
            throw std::runtime_error("the workbench image preview did not follow the selected theme");
        }
        expect(!picker->grab().isNull() && picker->styleSheet().contains(colors.text.name()),
               "the screenshot color preview did not follow the selected theme");
        expect(edit_toolbar->styleSheet().contains(dark ? "#1b2232" : "#f9fafc"),
               "the annotation toolbar did not follow the selected theme");
    }
    workbench.close();
    owner.close();
    capture.close();
}

void test_ocr_config_migration() {
    const QTemporaryDir directory;
    expect(directory.isValid(), "cannot isolate OCR config migration");
    const QDir root(directory.path());
    expect(root.mkpath("config") && root.mkpath("app/config"), "cannot create migration directories");
    const auto write = [&](const QString &name, const QByteArray &data) {
        QFile file(root.filePath(name));
        expect(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "cannot write config migration fixture");
    };
    const auto read = [&](const QString &name) {
        QFile file(root.filePath(name));
        expect(file.open(QIODevice::ReadOnly), "cannot read migrated config");
        return file.readAll();
    };
    write("config/ocr.yaml", "previous credentials\n");
    write("config/ocr.user.yaml", "previous user settings\n");
    write("config/ocr.providers.local.yaml", "previous provider settings\n");
    write("app/config/ocr.yaml", "bundled defaults\n");
    write("app/config/ocr.user.yaml", "current user settings\n");

    const auto app = root.filePath("app");
    expect(DesktopSettings::migrate_ocr_config(app).isEmpty(), "could not migrate existing OCR settings");
    expect(read("app/config/ocr.yaml") == "bundled defaults\n" &&
           read("app/config/ocr.dev.yaml") == "previous credentials\n" &&
           read("app/config/ocr.user.yaml") == "current user settings\n" &&
           read("app/config/ocr.providers.local.yaml") == "previous provider settings\n",
           "migration did not preserve previous and current settings");
    expect(QFile::remove(root.filePath("app/config/ocr.providers.local.yaml")), "could not remove the migrated override");
    expect(DesktopSettings::migrate_ocr_config(app).isEmpty() && !root.exists("app/config/ocr.providers.local.yaml"),
           "migration restored an override after it was removed");

    write("app/config/ocr.providers.yaml", "multimodal:\n  openai:\n    protocol: chat_completions\n"
          "    base_url: https://api.openai.com/v1\n    model: default-model\n");
    write("app/config/ocr.dev.yaml", "multimodal:\n  deepseek:\n    api_key: 'fixture-key'\n    timeout_seconds: 42\n");
    write("app/config/ocr.user.yaml", "ocr_services:\n  tencent:\n    secret_id: 'fixture-id'\n");
    expect(DesktopSettings::migrate_ocr_config(app).isEmpty(), "could not migrate a DeepSeek configuration");
    const std::filesystem::path config_dir(root.filePath("app/config").toStdWString());
    const auto providers = load_ocr_providers_config(config_dir);
    const auto credentials = load_ocr_config(config_dir);
    expect(providers.multimodal.at("openai").base_url == "https://api.deepseek.com" &&
           providers.multimodal.at("openai").model == "deepseek-flash" &&
           credentials.multimodal.at("openai").api_key == "fixture-key" &&
           credentials.multimodal.at("openai").timeout_seconds == 42 &&
           credentials.ocr_services.at("tencent").secret_id == "fixture-id", "migration lost configured values");
    OcrProviderYamlStore(config_dir).reset_provider(OcrProviderKind::multimodal, "openai");
    expect(DesktopSettings::migrate_ocr_config(app).isEmpty() &&
           load_ocr_providers_config(config_dir).multimodal.at("openai").model == "default-model" &&
           load_ocr_config(config_dir).multimodal.at("openai").api_key == "fixture-key",
           "migration undid a template reset or the reset changed credentials");
}

void test_ocr_settings() {
    const QTemporaryDir directory;
    expect(directory.isValid(), "cannot create OCR settings fixtures");
    const auto write = [&directory](const QString &name, const QByteArray &text) {
        QFile file(directory.filePath(name));
        expect(file.open(QIODevice::WriteOnly) && file.write(text) == text.size(), "cannot write OCR settings fixture");
    };
    const QByteArray published = "ocr_services:\n  sample:\n    display_name: Cloud OCR\n    protocol: tencent_ocr\n"
                                 "    host: ocr.example.test\n    action: GeneralAccurateOCR\n    api_version: '2018-11-19'\n"
                                 "multimodal:\n  openai:\n    protocol: chat_completions\n"
                                 "    base_url: https://vision.example.test\n    model: vision\n"
                                 "  anthropic:\n    protocol: anthropic_messages\n"
                                 "    base_url: https://anthropic.example.test/v1\n    model: claude\n";
    write("ocr.providers.yaml", published);
    write("ocr.dev.yaml", "ocr_services:\n  sample:\n    secret_id: legacy-id\n    secret_key: legacy-key\n");
    QSettings saved;
    saved.remove("ocr/detector");
    saved.remove("ocr/recognizer");
    saved.remove("ocr/dictionary");
    saved.setValue("ocr/models", directory.path());
    saved.setValue("ocr/config", directory.filePath("old-config"));
    auto settings = DesktopSettings::load();
    expect(settings.detector == directory.filePath("PP-OCRv5_server_det_infer.onnx"), "legacy model directory did not migrate");
    const auto app_config = QDir(QCoreApplication::applicationDirPath()).filePath("config");
    expect(settings.config == app_config, "a saved path overrode the application config directory");
    settings.config = directory.path();
    auto cloud = settings;
    cloud.backend = DesktopOcrBackend::multimodal;
    cloud.provider = "openai";
    expect(check_task_availability(cloud).ocr.contains("API Key"), "missing multimodal key was not reported");
    write("ocr.providers.yaml", "multimodal:\n  openai:\n    protocol: chat_completions\n    model: vision\n");
    expect(check_task_availability(cloud).ocr.contains(QStringLiteral("接口地址")), "missing endpoint was not reported");
    write("ocr.providers.yaml", "multimodal:\n  openai:\n    protocol: chat_completions\n    base_url: https://vision.example.test\n");
    expect(check_task_availability(cloud).ocr.contains(QStringLiteral("模型名")), "missing model name was not reported");
    write("ocr.providers.yaml", published);
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(settings, jobs);
    dialog.show();
    auto *auto_translate = dialog.findChild<QCheckBox *>("ocrAutoTranslateSelection");
    expect(auto_translate && auto_translate->isVisible() && auto_translate->isChecked(),
           "automatic selection translation was not enabled by default");
    auto_translate->setChecked(false);
    auto *detector = dialog.findChild<QLineEdit *>("ocrDetector");
    auto *recognizer = dialog.findChild<QLineEdit *>("ocrRecognizer");
    auto *dictionary = dialog.findChild<QLineEdit *>("ocrDictionary");
    expect(detector && recognizer && dictionary && detector->isVisible() && recognizer->isVisible() && dictionary->isVisible(),
           "local OCR did not expose three independent files");
    detector->setText(directory.filePath("my-detector.onnx"));
    recognizer->setText(directory.filePath("my-recognizer.onnx"));
    dictionary->setText(directory.filePath("my-dictionary.txt"));
    dialog.preferences().save();
    const auto reloaded = DesktopSettings::load();
    DesktopSettingsDialog saved_dialog(reloaded, jobs);
    auto *saved_auto_translate = saved_dialog.findChild<QCheckBox *>("ocrAutoTranslateSelection");
    expect(!reloaded.auto_translate_selection && saved_auto_translate && !saved_auto_translate->isChecked(),
           "automatic selection translation did not stay disabled after saving");
    auto_translate->setChecked(true);
    dialog.preferences().save();
    expect(reloaded.detector == detector->text() && reloaded.recognizer == recognizer->text() &&
           reloaded.dictionary == dictionary->text(), "OCR file choices did not persist independently");
    expect(reloaded.config == app_config && saved.value("ocr/config") == directory.filePath("old-config"),
           "saving settings persisted a custom OCR config directory");

    auto *source = dialog.findChild<QComboBox *>("ocrSource");
    auto *cloud_type = dialog.findChild<QComboBox *>("ocrCloudType");
    auto *provider = dialog.findChild<QComboBox *>("ocrProvider");
    auto *local_detection = dialog.findChild<QCheckBox *>("ocrLocalDetection");
    expect(source && cloud_type && provider && local_detection, "missing OCR service controls");
    expect(!cloud_type->isVisible(), "local OCR showed the cloud service type");
    source->setCurrentIndex(1);
    for (auto *label : dialog.findChildren<QLabel *>()) {
        expect(label->text() != QStringLiteral("配置目录"), "settings still offer a config directory field");
    }
    expect(cloud_type->isVisible() && provider->count() == 1 && provider->currentText() == "Cloud OCR" &&
           dialog.preferences().backend == DesktopOcrBackend::cloud_ocr, "cloud OCR list showed other service types");
    expect(!detector->isVisible() && !recognizer->isVisible() && !dictionary->isVisible(), "cloud OCR showed unused model fields");

    const auto edit = [&](const char *button_name, const QString &expected, const QString &replacement) {
        auto *button = dialog.findChild<QPushButton *>(button_name);
        expect(button && button->isEnabled(), "selected provider has no YAML editor");
        bool edited = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!window) return;
            auto *editor = window->findChild<QPlainTextEdit *>();
            auto *buttons = window->findChild<QDialogButtonBox *>();
            if (editor && buttons && editor->toPlainText().contains(expected)) {
                auto *highlighter = editor->document()->findChild<QSyntaxHighlighter *>();
                if (highlighter) {
                    highlighter->rehighlight();
                    edited = test_text_zoom(*editor, Qt::NoModifier) &&
                             !editor->document()->firstBlock().layout()->formats().empty();
                }
                editor->setPlainText(replacement);
                buttons->button(QDialogButtonBox::Save)->click();
            }
            if (window->isVisible()) window->reject();
        });
        button->click();
        expect(edited, "editor did not load and highlight the selected supplier's YAML");
    };
    cloud_type->setCurrentIndex(1);
    expect(provider->count() == 2 && provider->currentData() == "openai" &&
           provider->itemData(1) == "anthropic" && local_detection->isVisible() &&
           dialog.preferences().backend == DesktopOcrBackend::multimodal, "multimodal list showed other service types");
    expect(detector->isVisible(), "multimodal image translation did not expose its detector model");
    local_detection->setChecked(true);
    expect(detector->isVisible() && dialog.preferences().backend == DesktopOcrBackend::multimodal_with_detector,
           "multimodal OCR did not offer local text detection");
    edit("editOcrProvider", "vision.example.test", "protocol: chat_completions\nbase_url: https://vision.example.test\nmodel: updated\n");
    edit("editOcrCredentials", "api_key:", "api_key: 'test-vision-key'\ntimeout_seconds: 20\n");
    provider->setCurrentIndex(1);
    edit("editOcrProvider", "anthropic.example.test",
         "protocol: anthropic_messages\nbase_url: https://anthropic.example.test/v1\nmodel: updated-claude\n");
    dialog.preferences().save();
    auto reopened_settings = DesktopSettings::load();
    reopened_settings.config = directory.path();
    DesktopSettingsDialog reopened(reopened_settings, jobs);
    expect(reopened.findChild<QComboBox *>("ocrCloudType")->currentIndex() == 1 &&
           reopened.preferences().provider == "anthropic", "reopening settings did not restore the chosen protocol");
    cloud_type->setCurrentIndex(0);
    expect(provider->count() == 1 && provider->currentText() == "Cloud OCR" && !local_detection->isVisible() &&
           !detector->isVisible(), "cloud OCR retained multimodal options after switching service types");
    edit("editOcrCredentials", "legacy-id", "secret_id: 'test-id'\nsecret_key: 'test-key'\nregion: ''\ntimeout_seconds: 12\n");
    const std::filesystem::path path(directory.path().toStdWString());
    const auto providers = load_ocr_providers_config(path);
    const auto credentials = load_ocr_config(path);
    expect(providers.multimodal.at("openai").model == "updated" &&
           providers.multimodal.at("anthropic").protocol == MultimodalProtocol::anthropic &&
           providers.multimodal.at("anthropic").model == "updated-claude" &&
           providers.ocr_services.at("sample").host == "ocr.example.test",
           "provider update did not preserve the other supplier");
    expect(credentials.ocr_services.at("sample").secret_id == "test-id" &&
           credentials.multimodal.at("openai").api_key == "test-vision-key", "per-protocol credentials did not persist");
    const auto verify_key_reset = [&](bool save, const QStringList &expected, const QStringList &removed) {
        bool reset_worked = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!window) return;
            auto *editor = window->findChild<QPlainTextEdit *>();
            auto *buttons = window->findChild<QDialogButtonBox *>();
            if (editor && buttons) {
                for (auto *button : buttons->buttons()) {
                    if (buttons->buttonRole(button) != QDialogButtonBox::ResetRole) continue;
                    button->click();
                    const auto text = editor->toPlainText();
                    reset_worked = std::all_of(expected.begin(), expected.end(), [&](const auto &value) {
                        return text.contains(value);
                    }) && std::none_of(removed.begin(), removed.end(), [&](const auto &value) {
                        return text.contains(value);
                    });
                    if (reset_worked && save) buttons->button(QDialogButtonBox::Save)->click();
                    break;
                }
            }
            if (window->isVisible()) window->reject();
        });
        dialog.findChild<QPushButton *>("editOcrCredentials")->click();
        expect(reset_worked, "reset did not clear the OCR key values in the editor");
    };
    const QStringList secret_fields{"secret_id:", "secret_key:", "region:", "timeout_seconds: 12"};
    verify_key_reset(false, secret_fields, {"test-id", "test-key"});
    expect(load_ocr_config(path).ocr_services.at("sample").secret_id == "test-id",
           "cancelling the editor persisted a credential reset");
    QFile original(directory.filePath("ocr.providers.yaml"));
    expect(original.open(QIODevice::ReadOnly) && original.readAll() == published, "editor overwrote the shipped provider configuration");
    bool invalid_rejected = false;
    try {
        OcrProviderYamlStore(path).save(OcrProviderKind::ocr_service, "sample", OcrYamlPart::credentials, "timeout_seconds: -1");
    } catch (const std::invalid_argument &) {
        invalid_rejected = true;
    }
    expect(invalid_rejected && load_ocr_config(path).ocr_services.at("sample").secret_id == "test-id",
           "invalid YAML settings overwrote working credentials");
    verify_key_reset(true, secret_fields, {"test-id", "test-key"});
    const auto cleared_ocr = load_ocr_config(path);
    const auto &cleared_service = cleared_ocr.ocr_services.at("sample");
    expect(cleared_service.secret_id.empty() && cleared_service.secret_key.empty() &&
           cleared_service.timeout_seconds == 12 && cleared_ocr.multimodal.at("openai").api_key == "test-vision-key",
           "the saved reset did not clear only the selected OCR credentials");

    edit("editOcrProvider", "ocr.example.test", "protocol: tencent_ocr\nhost: local.example.test\n"
                                                   "action: GeneralAccurateOCR\napi_version: '2018-11-19'\n");
    cloud_type->setCurrentIndex(1);
    const auto reset_provider = [&](bool save) {
        bool restored = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!window) return;
            auto *editor = window->findChild<QPlainTextEdit *>();
            auto *buttons = window->findChild<QDialogButtonBox *>();
            if (editor && buttons && editor->toPlainText().contains("model: updated")) {
                for (auto *button : buttons->buttons()) {
                    if (buttons->buttonRole(button) == QDialogButtonBox::ResetRole) {
                        button->click();
                        restored = editor->toPlainText().contains("model: vision");
                        break;
                    }
                }
                if (restored && save) {
                    buttons->button(QDialogButtonBox::Save)->click();
                }
            }
            if (window->isVisible()) window->reject();
        });
        dialog.findChild<QPushButton *>("editOcrProvider")->click();
        expect(restored, "reset did not restore the shipped YAML in the editor");
    };
    reset_provider(false);
    expect(load_ocr_providers_config(path).multimodal.at("openai").model == "updated",
           "cancelling the editor persisted a provider reset");
    reset_provider(true);
    const auto reset_providers = load_ocr_providers_config(path);
    expect(reset_providers.multimodal.at("openai").model == "vision" && provider->currentData() == "openai" &&
           reset_providers.ocr_services.at("sample").host == "local.example.test",
           "the saved reset did not restore just the selected supplier");
    QFile overrides(directory.filePath("ocr.providers.local.yaml"));
    expect(overrides.open(QIODevice::ReadOnly) && !overrides.readAll().contains("openai:"),
           "reset copied the default into the overrides instead of removing the override");
    expect(load_ocr_config(path).multimodal.at("openai").api_key == "test-vision-key", "provider reset changed API credentials");
    verify_key_reset(true, {"api_key:", "timeout_seconds: 20"}, {"test-vision-key"});
    const auto cleared_vision = load_ocr_config(path).multimodal.at("openai");
    expect(cleared_vision.api_key.empty() && cleared_vision.timeout_seconds == 20,
           "the saved reset did not clear the multimodal OCR key");
}

void test_initial_model_paths_are_empty() {
    QSettings saved;
    const QStringList keys{"ocr/models", "ocr/detector", "ocr/recognizer", "ocr/dictionary"};
    std::array<QVariant, 4> previous;
    std::array<bool, 4> existed{};
    for (std::size_t index = 0; index < keys.size(); ++index) {
        existed[index] = saved.contains(keys[index]);
        previous[index] = saved.value(keys[index]);
        saved.remove(keys[index]);
    }
    const auto restore = qScopeGuard([&] {
        for (std::size_t index = 0; index < keys.size(); ++index) {
            if (existed[index]) {
                saved.setValue(keys[index], previous[index]);
            } else {
                saved.remove(keys[index]);
            }
        }
    });
    const auto settings = DesktopSettings::load();
    expect(settings.detector.isEmpty() && settings.recognizer.isEmpty() && settings.dictionary.isEmpty(),
           "fresh OCR settings were prefilled with a development machine model path");
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(settings, jobs);
    auto *detector = dialog.findChild<QLineEdit *>("ocrDetector");
    auto *recognizer = dialog.findChild<QLineEdit *>("ocrRecognizer");
    auto *dictionary = dialog.findChild<QLineEdit *>("ocrDictionary");
    expect(detector && recognizer && dictionary && detector->text().isEmpty() &&
           recognizer->text().isEmpty() && dictionary->text().isEmpty(),
           "the initial OCR model fields were not left blank");
}

void test_capture_shortcut() {
    auto settings = DesktopSettings::load();
    expect(settings.capture_color_format == CaptureColorFormat::rgb, "the capture color format did not default to RGB");
    settings.hotkey = CaptureShortcut::from_string("Ctrl+A");
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(settings, jobs);
    dialog.show();
    dialog.focus_hotkey();
    auto *recorder = dialog.findChild<QLineEdit *>("captureShortcut");
    auto *color_format = dialog.findChild<QComboBox *>("captureColorFormat");
    expect(recorder && recorder->isVisible(), "the screenshot shortcut recorder is missing");
    expect(color_format && color_format->isVisible() && color_format->currentText() == "RGB",
           "the screenshot tab did not show the current color format");
    color_format->setCurrentIndex(color_format->findData(static_cast<int>(CaptureColorFormat::hsv)));
    auto capture_settings = settings;
    capture_settings.capture_color_format = dialog.preferences().capture_color_format;
    capture_settings.save();
    expect(DesktopSettings::load().capture_color_format == CaptureColorFormat::hsv,
           "the selected color format was not saved");
    settings.save();
    expect(dialog.preferences().hotkey.to_string() == "Ctrl+A", "the existing screenshot shortcut did not load");

    const auto send_key = [recorder](QEvent::Type type, Qt::Key key, Qt::KeyboardModifiers modifiers, bool repeat = false) {
        QKeyEvent event(type, key, modifiers, {}, repeat);
        QApplication::sendEvent(recorder, &event);
    };
    constexpr auto ctrl_alt = Qt::ControlModifier | Qt::AltModifier;
    send_key(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    send_key(QEvent::KeyPress, Qt::Key_Alt, ctrl_alt);
    send_key(QEvent::KeyPress, Qt::Key_K, ctrl_alt);
    send_key(QEvent::KeyRelease, Qt::Key_K, ctrl_alt);
    send_key(QEvent::KeyRelease, Qt::Key_Alt, Qt::ControlModifier);
    expect(dialog.preferences().hotkey.to_string() == "Ctrl+Alt+K", "recording dropped one of the two modifiers");

    send_key(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
    send_key(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier, true);
    send_key(QEvent::KeyPress, Qt::Key_B, Qt::ControlModifier);
    send_key(QEvent::KeyRelease, Qt::Key_A, Qt::ControlModifier);
    send_key(QEvent::KeyRelease, Qt::Key_B, Qt::ControlModifier);
    const auto chord = dialog.preferences().hotkey;
    expect(chord.is_valid() && chord.second == Qt::Key_B && recorder->text() == chord.display_text(),
           "recording did not retain both held letters");
    dialog.preferences().save();
    expect(DesktopSettings::load().hotkey.display_text() == chord.display_text(), "the held key combination did not persist");

    send_key(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
    send_key(QEvent::KeyRelease, Qt::Key_A, Qt::ControlModifier);
    send_key(QEvent::KeyPress, Qt::Key_B, Qt::ControlModifier);
    send_key(QEvent::KeyRelease, Qt::Key_B, Qt::ControlModifier);
    expect(dialog.preferences().hotkey.to_string() == "Ctrl+B", "sequential letters were incorrectly recorded as a held combination");

    CaptureChordState state;
    expect(!state.update(chord, VK_LCONTROL, true) && !state.update(chord, 'A', true) &&
           !state.update(chord, 'A', false) && !state.update(chord, 'B', true), "non-overlapping keys triggered the shortcut");
    expect(state.update(chord, 'A', true) && !state.update(chord, 'A', true), "reversed chord did not fire exactly once");
    expect(!state.update(chord, 'B', false) && !state.update(chord, VK_LMENU, true) &&
           !state.update(chord, 'B', true), "an extra modifier triggered the shortcut");
    expect(!state.update(chord, VK_LMENU, false) && !state.update(chord, 'A', false) &&
           state.update(chord, 'A', true), "releasing a modifier triggered the shortcut or the chord did not rearm");
    if (QApplication::platformName() == "windows") {
        const auto keyboard_sink = []() -> HWND {
            UINT count = 0;
            expect(GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE)) != UINT(-1),
                   "cannot query Windows raw input registrations");
            if (!count) {
                return nullptr;
            }
            std::vector<RAWINPUTDEVICE> devices(count);
            const auto found = GetRegisteredRawInputDevices(devices.data(), &count, sizeof(RAWINPUTDEVICE));
            expect(found != UINT(-1), "cannot list Windows raw input registrations");
            for (const auto &device : devices) {
                if (device.usUsagePage == 0x01 && device.usUsage == 0x06 && (device.dwFlags & RIDEV_INPUTSINK)) {
                    return device.hwndTarget;
                }
            }
            return nullptr;
        };
        {
            DesktopApp desktop;
            const auto sink = keyboard_sink();
            expect(sink && IsWindow(sink), "Windows did not register a background window for the saved chord");
        }
        expect(!keyboard_sink(), "closing the desktop app left the chord registered");
    }
    QSettings{}.remove("capture/hotkey");
}

void test_hold_shortcut_state() {
    using Change = HoldShortcutState::Change;
    const auto f8 = CaptureShortcut::from_string("F8");
    const auto chord = CaptureShortcut::from_string("Ctrl+Shift+Z");
    expect(f8.is_valid() && chord.is_valid(), "the hold-state fixtures were not valid shortcuts");
    HoldShortcutState state;
    expect(state.update(f8, VK_F8, true) == Change::started, "pressing F8 did not start a hold");
    expect(state.held(), "the hold state did not stay pressed");
    expect(state.update(f8, VK_F8, true) == Change::none, "auto-repeat restarted the hold");
    expect(state.update(f8, VK_F8, false) == Change::ended, "releasing F8 did not end the hold");
    expect(state.update(f8, VK_F8, false) == Change::none, "a repeated release changed the hold state");

    state.update(f8, VK_LCONTROL, true);
    expect(state.update(f8, VK_F8, true) == Change::none, "an extra modifier started an F8 hold");
    expect(state.update(f8, VK_F8, false) == Change::none, "releasing a blocked F8 changed the state");
    state.update(f8, VK_LCONTROL, false);
    state.reset();

    expect(state.update(chord, VK_LCONTROL, true) == Change::none &&
           state.update(chord, VK_LSHIFT, true) == Change::none &&
           state.update(chord, 'Z', true) == Change::started,
           "a held Ctrl+Shift+Z chord did not start");
    expect(state.update(chord, 'Z', true) == Change::none, "auto-repeat restarted the chord hold");
    expect(state.update(chord, VK_LSHIFT, false) == Change::ended, "releasing one chord modifier did not end the hold");
    expect(state.update(chord, VK_LSHIFT, true) == Change::started, "pressing the chord modifier again did not restart the hold");
}

void test_magnifier_settings() {
    const auto original = DesktopSettings::load();
    const auto restore = qScopeGuard([&] {
        original.save();
        QSettings{}.sync();
    });
    {
        QSettings saved;
        saved.remove("magnifier/enabled");
        saved.remove("magnifier/mode");
        saved.remove("magnifier/hotkey");
    }
    const auto defaults = DesktopSettings::load();
    expect(defaults.magnifier_enabled, "the magnifier should be enabled by default");
    expect(defaults.magnifier_hotkey.to_string() == "Alt+T", "the magnifier shortcut should default to Alt+T");
    expect(defaults.magnifier_mode == MagnifierMode::toggle, "the magnifier should use toggle mode by default");
    expect(magnifier_hold_delay_ms > 0, "the magnifier is missing its hold delay");

    DesktopJobs jobs;
    DesktopSettingsDialog dialog(defaults, jobs);
    dialog.show();
    QApplication::processEvents();
    auto *enabled = dialog.findChild<QCheckBox *>("magnifierEnabled");
    auto *mode = dialog.findChild<QComboBox *>("magnifierMode");
    auto *shortcut = dialog.findChild<QLineEdit *>("magnifierShortcut");
    expect(enabled && enabled->isChecked() && mode && mode->isEnabled() &&
           mode->currentData().toInt() == static_cast<int>(MagnifierMode::toggle) && shortcut && shortcut->isEnabled(),
           "the magnifier settings did not load enabled");
    enabled->setChecked(false);
    expect(!shortcut->isEnabled(), "unchecking the magnifier left its shortcut editable");
    expect(!mode->isEnabled(), "unchecking the magnifier left its trigger mode editable");
    expect(shortcut->toolTip().contains("未开启"), "the disabled shortcut did not explain that the magnifier is off");
    QHelpEvent help(QEvent::ToolTip, QPoint(4, 4), shortcut->mapToGlobal(QPoint(4, 4)));
    QApplication::sendEvent(shortcut, &help);
    expect(QToolTip::text().contains("未开启"), "hovering the disabled shortcut did not show the disabled hint");
    QToolTip::hideText();
    auto preferences = dialog.preferences();
    expect(!preferences.magnifier_enabled && preferences.magnifier_hotkey.to_string() == "Alt+T" &&
           preferences.magnifier_mode == MagnifierMode::toggle,
           "unchecking the magnifier did not reach the saved preferences");
    enabled->setChecked(true);
    expect(shortcut->isEnabled(), "checking the magnifier did not re-enable its shortcut");
    expect(mode->isEnabled(), "checking the magnifier did not re-enable its trigger mode");
    mode->setCurrentIndex(mode->findData(static_cast<int>(MagnifierMode::hold)));
    expect(dialog.preferences().magnifier_mode == MagnifierMode::hold,
           "selecting the hold mode did not reach the saved preferences");

    dialog.focus_magnifier_hotkey();
    const auto send_key = [shortcut](QEvent::Type type, Qt::Key key, Qt::KeyboardModifiers modifiers) {
        QKeyEvent event(type, key, modifiers);
        QApplication::sendEvent(shortcut, &event);
    };
    constexpr auto ctrl_shift = Qt::ControlModifier | Qt::ShiftModifier;
    send_key(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    send_key(QEvent::KeyPress, Qt::Key_Shift, ctrl_shift);
    send_key(QEvent::KeyPress, Qt::Key_Z, ctrl_shift);
    send_key(QEvent::KeyRelease, Qt::Key_Z, ctrl_shift);
    send_key(QEvent::KeyRelease, Qt::Key_Shift, Qt::ControlModifier);
    send_key(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
    expect(dialog.preferences().magnifier_hotkey.to_string() == "Ctrl+Shift+Z",
           "recording did not update the magnifier shortcut");
    dialog.preferences().save();
    const auto reloaded = DesktopSettings::load();
    expect(reloaded.magnifier_enabled && reloaded.magnifier_hotkey.to_string() == "Ctrl+Shift+Z" &&
           reloaded.magnifier_mode == MagnifierMode::hold,
           "the magnifier shortcut and trigger mode were not persisted");

    auto disabled = reloaded;
    disabled.magnifier_enabled = false;
    disabled.save();
    DesktopSettingsDialog disabled_dialog(DesktopSettings::load(), jobs);
    auto *disabled_enabled = disabled_dialog.findChild<QCheckBox *>("magnifierEnabled");
    auto *disabled_mode = disabled_dialog.findChild<QComboBox *>("magnifierMode");
    auto *disabled_shortcut = disabled_dialog.findChild<QLineEdit *>("magnifierShortcut");
    expect(disabled_enabled && !disabled_enabled->isChecked() && disabled_mode && !disabled_mode->isEnabled() &&
           disabled_shortcut && !disabled_shortcut->isEnabled(),
           "a saved unchecked magnifier did not reopen disabled");

    {
        QSettings legacy;
        legacy.setValue("magnifier/hotkey", "F8");
        legacy.remove("magnifier/mode");
        const auto migrated = DesktopSettings::load();
        expect(migrated.magnifier_mode == MagnifierMode::toggle && migrated.magnifier_hotkey.to_string() == "Alt+T",
               "the previous default F8 shortcut was not migrated to toggle mode with Alt+T");
        legacy.setValue("magnifier/mode", "toggle");
        legacy.setValue("magnifier/hotkey", "F8");
        expect(DesktopSettings::load().magnifier_hotkey.to_string() == "F8",
               "an explicitly saved F8 shortcut was lost after the mode was stored");
    }
}

void test_desktop_magnifier() {
    if (QApplication::platformName() != "windows") {
        return;
    }
    POINT original_cursor{};
    GetPhysicalCursorPos(&original_cursor);
    const auto restore_cursor = qScopeGuard([&] { SetPhysicalCursorPos(original_cursor.x, original_cursor.y); });

    auto *primary = QApplication::primaryScreen();
    const auto area = primary->availableGeometry();
    const QRect fixture_rect(area.center() - QPoint(140, 100), QSize(280, 200));
    QWidget fixture(nullptr, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    fixture.setWindowTitle(QStringLiteral("Magnifier fixture"));
    fixture.setAttribute(Qt::WA_DeleteOnClose, false);
    QPalette palette = fixture.palette();
    palette.setColor(QPalette::Window, QColor("#1a73e8"));
    fixture.setPalette(palette);
    fixture.setAutoFillBackground(true);
    fixture.setGeometry(fixture_rect);
    fixture.show();
    fixture.raise();
    fixture.activateWindow();
    QApplication::processEvents();
    QThread::msleep(80);
    QApplication::processEvents();
    place_test_cursor(native_client_point(fixture, fixture.rect().center()));
    QApplication::processEvents();
    QThread::msleep(60);
    QApplication::processEvents();

    DesktopMagnifier magnifier;
    expect(magnifier.windowFlags().testFlag(Qt::WindowTransparentForInput) &&
           magnifier.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus),
           "the magnifier window can take pointer input or focus");
    magnifier.begin();
    QApplication::processEvents();
    expect(magnifier.isVisible(), "the magnifier did not appear");
    expect(QApplication::activeWindow() != &magnifier, "the magnifier activated itself");
    expect(primary->availableGeometry().contains(magnifier.geometry()), "the magnifier left the screen");
    expect(!magnifier.sample_rectangle().intersects(magnifier.geometry()),
           "the magnifier overlapped the area it samples");
    expect(magnifier.sample_rectangle().contains(QCursor::pos()), "the sampled area was not around the cursor");
    expect(!magnifier.sample().isNull() && magnifier.sampled_pixel().x() >= 0 &&
           magnifier.sampled_pixel().x() < magnifier.sample().width(),
           "the magnifier did not capture a sample under the cursor");
    expect(magnifier.sample().pixelColor(magnifier.sampled_pixel()) == QColor("#1a73e8"),
           qPrintable(QString("the magnifier sampled the wrong screen pixel: got %1 at %2,%3 of %4×%5, cursor %6,%7 on %8 dpr %9, sample rect %10,%11 %12×%13, lens %14,%15 %16×%17")
                          .arg(magnifier.sample().pixelColor(magnifier.sampled_pixel()).name())
                          .arg(magnifier.sampled_pixel().x()).arg(magnifier.sampled_pixel().y())
                          .arg(magnifier.sample().width()).arg(magnifier.sample().height())
                          .arg(QCursor::pos().x()).arg(QCursor::pos().y())
                          .arg(primary->name()).arg(primary->devicePixelRatio())
                          .arg(magnifier.sample_rectangle().x()).arg(magnifier.sample_rectangle().y())
                          .arg(magnifier.sample_rectangle().width()).arg(magnifier.sample_rectangle().height())
                          .arg(magnifier.geometry().x()).arg(magnifier.geometry().y())
                          .arg(magnifier.geometry().width()).arg(magnifier.geometry().height())));
    expect(magnifier.sample().width() * DesktopMagnifier::zoom_factor <
               magnifier.width() * magnifier.devicePixelRatioF() &&
           magnifier.sample().height() * DesktopMagnifier::zoom_factor <
               magnifier.height() * magnifier.devicePixelRatioF(),
           "the magnifier did not enlarge its sample");

    const auto previous_rectangle = magnifier.sample_rectangle();
    place_test_cursor(native_client_point(fixture, fixture.rect().center() + QPoint(30, 20)));
    QElapsedTimer refresh_timer;
    refresh_timer.start();
    while (magnifier.sample_rectangle() == previous_rectangle && refresh_timer.elapsed() < 1000) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    expect(magnifier.sample_rectangle() != previous_rectangle, "the magnifier did not follow the cursor");
    expect(magnifier.sample().pixelColor(magnifier.sampled_pixel()) == QColor("#1a73e8"),
           "the refreshed magnifier sampled the wrong pixel");

    for (auto *screen : QApplication::screens()) {
        if (screen == primary) {
            continue;
        }
        place_test_cursor(native_screen_rect(screen).center());
        const auto before_move = magnifier.sample_rectangle();
        QElapsedTimer move_timer;
        move_timer.start();
        while (magnifier.sample_rectangle() == before_move && move_timer.elapsed() < 1000) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        expect(magnifier.sample_rectangle() != before_move, "the magnifier did not refresh on another screen");
        expect(screen->geometry().contains(magnifier.sample_rectangle().center()),
               "the magnifier sampled another screen after the cursor crossed displays");
        expect(screen->availableGeometry().contains(magnifier.geometry()),
               "the magnifier was placed outside the cursor screen");
        expect(!magnifier.sample().isNull(), "the magnifier lost its sample after crossing displays");
    }

    magnifier.end();
    expect(!magnifier.isVisible(), "ending the magnifier left it visible");
    fixture.close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void test_magnifier_hold() {
    if (QApplication::platformName() != "windows") {
        return;
    }
    const auto original = DesktopSettings::load();
    const auto restore = qScopeGuard([&] {
        original.save();
        QSettings{}.sync();
    });
    auto settings = original;
    settings.magnifier_enabled = true;
    settings.magnifier_mode = MagnifierMode::hold;
    settings.magnifier_hotkey = CaptureShortcut::from_string("F8");
    settings.hotkey = CaptureShortcut::from_string("Ctrl+Alt+A");
    settings.save();
    QSettings{}.sync();

    DesktopApp desktop;
    const auto release_key = qScopeGuard([&] { send_test_key(VK_F8, false); });
    const auto magnifier_window = []() -> QWidget * {
        for (auto *widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && widget->objectName() == "desktopMagnifier") {
                return widget;
            }
        }
        return nullptr;
    };
    const auto wait_for_magnifier = [&](bool visible, int timeout) {
        QElapsedTimer timer;
        timer.start();
        while ((magnifier_window() != nullptr) != visible && timer.elapsed() < timeout) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        QApplication::processEvents();
        return (magnifier_window() != nullptr) == visible;
    };
    expect(!magnifier_window(), "the magnifier was visible before holding its shortcut");

    send_test_key(VK_F8, true);
    QApplication::processEvents();
    QThread::msleep(magnifier_hold_delay_ms / 4);
    send_test_key(VK_F8, false);
    QApplication::processEvents();
    QThread::msleep(magnifier_hold_delay_ms + 120);
    QApplication::processEvents();
    expect(!magnifier_window(), "a short tap showed the magnifier");

    send_test_key(VK_F8, true);
    QElapsedTimer elapsed;
    elapsed.start();
    while (elapsed.elapsed() < magnifier_hold_delay_ms / 2) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    expect(!magnifier_window(), "the magnifier appeared before the hold delay elapsed");
    expect(wait_for_magnifier(true, magnifier_hold_delay_ms + 800), "holding F8 did not show the magnifier after the delay");
    send_test_key(VK_F8, false);
    expect(wait_for_magnifier(false, 800), "releasing F8 did not hide the magnifier");
}

void test_magnifier_toggle() {
    if (QApplication::platformName() != "windows") {
        return;
    }
    const auto original = DesktopSettings::load();
    const auto restore = qScopeGuard([&] {
        original.save();
        QSettings{}.sync();
    });
    auto settings = original;
    settings.magnifier_enabled = true;
    settings.magnifier_mode = MagnifierMode::toggle;
    settings.magnifier_hotkey = CaptureShortcut::from_string("Alt+T");
    settings.hotkey = CaptureShortcut::from_string("Ctrl+Alt+A");
    settings.save();
    QSettings{}.sync();

    DesktopApp desktop;
    const auto release_keys = qScopeGuard([&] {
        send_test_key('T', false);
        send_test_key(VK_MENU, false);
    });
    const auto magnifier_window = []() -> QWidget * {
        for (auto *widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && widget->objectName() == "desktopMagnifier") {
                return widget;
            }
        }
        return nullptr;
    };
    const auto wait_for_magnifier = [&](bool visible, int timeout) {
        QElapsedTimer timer;
        timer.start();
        while ((magnifier_window() != nullptr) != visible && timer.elapsed() < timeout) {
            QApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(5);
        }
        QApplication::processEvents();
        return (magnifier_window() != nullptr) == visible;
    };
    const auto press_shortcut = [&] {
        send_test_key(VK_MENU, true);
        QApplication::processEvents();
        send_test_key('T', true);
        QApplication::processEvents();
        send_test_key('T', false);
        send_test_key(VK_MENU, false);
        QApplication::processEvents();
    };
    expect(!magnifier_window(), "the magnifier was visible before pressing Alt+T");
    press_shortcut();
    expect(wait_for_magnifier(true, 800), "pressing Alt+T in toggle mode did not show the magnifier");
    QThread::msleep(80);
    QApplication::processEvents();
    expect(magnifier_window(), "releasing Alt+T hid the magnifier in toggle mode");
    press_shortcut();
    expect(wait_for_magnifier(false, 800), "pressing Alt+T again did not hide the magnifier");
}

bool wait_for_service_status(DesktopSettingsDialog &dialog, const QString &text, int timeout = 3500) {
    auto *label = dialog.findChild<QLabel *>("translationServiceStatus");
    expect(label != nullptr, "translation service indicator is missing");
    QEventLoop loop;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (label->text() == text) {
            loop.quit();
        }
    });
    poll.start(20);
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    loop.exec();
    return label->text() == text;
}

void test_service_status() {
    QTcpServer endpoint;
    expect(endpoint.listen(QHostAddress::LocalHost, 0), "could not start the test health endpoint");
    QObject::connect(&endpoint, &QTcpServer::newConnection, &endpoint, [&] {
        auto *socket = endpoint.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
            if (socket->peek(socket->bytesAvailable()).contains("\r\n\r\n")) {
                const QByteArray payload = R"({"status":"ok"})";
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                              QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
                socket->disconnectFromHost();
            }
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    });
    QSettings saved;
    const auto original_settings = DesktopSettings::load();
    saved.setValue("translation/backend", "cloud");
    auto settings = DesktopSettings::load();
    expect(settings.translation.backend == DesktopTranslationBackend::local,
           "the removed translation service did not fall back to the local model");
    expect(settings.translation.batch_mode == TranslationBatchMode::automatic,
           "legacy settings did not default to automatic translation");
    saved.setValue("translation/batch_mode", 999);
    expect(DesktopSettings::load().translation.batch_mode == TranslationBatchMode::automatic,
           "an unknown translation mode did not fall back to automatic");
    saved.remove("translation/batch_mode");
    saved.remove("translation/backend");
    settings.translation.listen_port = endpoint.serverPort();
    settings.language = QStringLiteral("旧版自定义语言");
    const QTemporaryDir config;
    expect(config.isValid(), "cannot isolate translation settings");
    const QDir deployed(settings.config);
    const QDir isolated(config.path());
    for (const auto *file : {"translation.yaml", "translation.providers.yaml"}) {
        expect(QFile::copy(deployed.filePath(file), isolated.filePath(file)), "missing deployed translation defaults");
    }
    settings.config = config.path();
    DesktopJobs jobs;
    DesktopSettingsDialog dialog(settings, jobs);
    auto *navigation = dialog.findChild<QListWidget *>("settingsNavigation");
    auto *pages = dialog.findChild<QStackedWidget *>("settingsPages");
    expect(navigation && pages && navigation->count() == 4, "settings categories are missing");
    navigation->setCurrentRow(1);
    dialog.show();
    expect(wait_for_service_status(dialog, QStringLiteral("所选模型未启动")),
           "an unrelated endpoint was shown as the bundled service");
    const auto *page = pages->currentWidget();
    auto *service = page->findChild<QComboBox *>("translationService");
    expect(service && !service->isEditable() && service->count() == 2 &&
           service->currentText() == QStringLiteral("本地模型"), "translation service was not a dropdown");
    auto *batch_mode = page->findChild<QComboBox *>("translationBatchMode");
    expect(batch_mode && !batch_mode->isEditable() && batch_mode->count() == 3 && batch_mode->isVisible() &&
           batch_mode->currentData().toInt() == static_cast<int>(TranslationBatchMode::automatic),
           "translation mode was not an automatic-by-default dropdown");
    batch_mode->setCurrentText(QStringLiteral("分组"));
    expect(dialog.preferences().translation.batch_mode == TranslationBatchMode::grouped,
           "local translation could not select grouping");
    auto *language = page->findChild<QComboBox *>("translationLanguage");
    expect(language && !language->isEditable() && language->currentText() == QStringLiteral("简体中文"),
           "the target language did not fall back to the supported list");
    language->setCurrentText(QStringLiteral("英语"));
    expect(dialog.preferences().language == QStringLiteral("英语"), "the selected target language was not captured");
    const auto labels = page->findChildren<QLabel *>();
    expect(std::none_of(labels.begin(), labels.end(), [](const auto *label) {
        return label->text() == QStringLiteral("服务程序") || label->text() == QStringLiteral("连接端口");
    }), "translation settings still offered an external local service");

    const auto *status = page->findChild<QLabel *>("translationConfigStatus");
    const auto *local_status = page->findChild<QLabel *>("translationServiceStatus");
    const auto *credentials = page->findChild<QPushButton *>("editTranslationCredentials");
    const auto *configuration = page->findChild<QPushButton *>("editTranslationProvider");
    service->setCurrentIndex(service->findData(static_cast<int>(DesktopTranslationBackend::language_model)));
    expect(batch_mode->isVisible() && dialog.preferences().translation.batch_mode == TranslationBatchMode::grouped,
           "switching services hid or cleared the translation mode");
    batch_mode->setCurrentText(QStringLiteral("逐块"));
    expect(dialog.preferences().translation.batch_mode == TranslationBatchMode::sequential,
           "language model translation could not select sequential requests");
    auto *protocol = page->findChild<QComboBox *>("translationProtocol");
    expect(protocol && protocol->isVisible() && protocol->count() == 2 && protocol->currentData() == "openai" &&
           !local_status->isVisible() && status && status->text().contains("API Key"), "language model translation settings are missing");
    expect(credentials && credentials->isVisible() && configuration && configuration->isVisible(),
           "language model translation editors were not available");
    protocol->setCurrentIndex(protocol->findData("anthropic"));
    const auto model = dialog.preferences();
    expect(model.translation.backend == DesktopTranslationBackend::language_model &&
           model.translation.protocol == "anthropic" &&
           status->text().contains("API Key"), "changing the translation protocol did not update model settings");
    const TranslationYamlStore store(std::filesystem::path(config.path().toStdWString()));
    store.save("anthropic", TranslationYamlPart::credentials, "api_key: 'test-translation-key'\ntimeout_seconds: 37\n");
    bool cleared = false;
    QTimer::singleShot(0, &dialog, [&] {
        auto *window = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!window) return;
        auto *editor = window->findChild<QPlainTextEdit *>();
        auto *buttons = window->findChild<QDialogButtonBox *>();
        if (editor && buttons && editor->toPlainText().contains("test-translation-key")) {
            for (auto *button : buttons->buttons()) {
                if (buttons->buttonRole(button) != QDialogButtonBox::ResetRole) continue;
                button->click();
                const auto text = editor->toPlainText();
                cleared = text.contains("api_key:") && text.contains("timeout_seconds: 37") &&
                          !text.contains("test-translation-key");
                if (cleared) buttons->button(QDialogButtonBox::Save)->click();
                break;
            }
        }
        if (window->isVisible()) window->reject();
    });
    page->findChild<QPushButton *>("editTranslationCredentials")->click();
    const auto cleared_translation = store.model_credentials("anthropic");
    expect(cleared && cleared_translation.api_key.empty() && cleared_translation.timeout_seconds == 37,
           "reset did not clear the translation key while preserving its timeout");
    service->setCurrentIndex(service->findData(static_cast<int>(DesktopTranslationBackend::local)));
    expect(local_status->isVisible() && !protocol->isVisible(),
           "switching back did not restore local translation settings");
    for (const auto &label : {QStringLiteral("分组"), QStringLiteral("逐块"), QStringLiteral("自动")}) {
        batch_mode->setCurrentText(label);
        const auto chosen = dialog.preferences().translation.batch_mode;
        dialog.preferences().save();
        auto reloaded = DesktopSettings::load();
        expect(reloaded.translation.batch_mode == chosen, "the selected translation mode did not persist");
        reloaded.config = config.path();
        DesktopSettingsDialog reopened(reloaded, jobs);
        expect(reopened.findChild<QComboBox *>("translationBatchMode")->currentText() == label,
               "the translation mode was not restored in the reopened dialog");
    }
    original_settings.save();
}

void test_selection_translation() {
    QTcpServer endpoint;
    expect(endpoint.listen(QHostAddress::LocalHost, 0), "could not start the test translation endpoint");
    int requests = 0;
    bool first_cancelled = false;
    QObject::connect(&endpoint, &QTcpServer::newConnection, &endpoint, [&] {
        auto *socket = endpoint.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            const auto request = socket->peek(socket->bytesAvailable());
            if (!request.contains("\r\n\r\n")) {
                return;
            }
            QByteArray response;
            if (request.contains("First selection")) {
                socket->readAll();
                ++requests;
                QObject::connect(socket, &QTcpSocket::disconnected, &endpoint, [&] { first_cancelled = true; });
                return;
            } else if (request.contains("Second selection")) {
                ++requests;
                response = R"({"choices":[{"finish_reason":"stop","message":{"content":"Latest translation"}}]})";
            } else {
                return;
            }
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(response.size()) + "\r\n\r\n" + response);
            socket->disconnectFromHost();
        });
    });

    const auto settings = DesktopSettings::load();
    const QString original = "First selection\nSecond selection";
    QSplitter window;
    auto *source = new QPlainTextEdit(original);
    source->setReadOnly(true);
    window.addWidget(source);
    auto *panel = new SelectionTranslation(*source, [&endpoint](const auto &, QObject &, auto ready) {
        ready(endpoint.serverPort(), {});
    }, &window);
    window.addWidget(panel);
    panel->hide();
    window.resize(650, 300);
    window.show();
    QApplication::processEvents();
    auto *loading = panel->findChild<QWidget *>("selectionTranslationLoading");
    auto *output = panel->findChild<QPlainTextEdit *>("selectionTranslationText");
    expect(loading && output && panel->isHidden(), "selection translation did not start hidden");
    const auto select = [&](int first, int last) {
        auto cursor = source->textCursor();
        cursor.setPosition(first);
        cursor.setPosition(last, QTextCursor::KeepAnchor);
        source->setTextCursor(cursor);
    };
    const auto wait_until = [](auto ready) {
        QEventLoop loop;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (ready()) loop.quit(); });
        poll.start(10);
        QTimer::singleShot(2500, &loop, &QEventLoop::quit);
        loop.exec();
        return ready();
    };
    select(0, original.indexOf('\n'));
    expect(panel->isVisible() && loading->isVisible() && output->isHidden(), "the selection did not show inline progress");
    expect(wait_until([&] { return requests == 1; }), "first selection did not reach the translation service");
    select(original.indexOf('\n') + 1, original.size());
    expect(wait_until([&] { return first_cancelled && output->toPlainText() == "Latest translation"; }) &&
           requests == 2 && !loading->isVisible(), "replacing the selection did not cancel the old request");
    QApplication::processEvents();
    expect(source->mapToGlobal(QPoint()).y() == output->mapToGlobal(QPoint()).y(),
           "the translated text did not align with the original");
    select(0, 0);
    expect(panel->isHidden(), "clearing the selection did not hide the translation pane");

    auto local = settings;
    local.auto_translate_selection = false;
    local.save();
    DesktopJobs jobs;
    auto *disabled_window = show_task_progress(DesktopTask::recognize);
    show_result(QStringLiteral("识别结果"), original, false, {}, {}, 0, disabled_window, &jobs);
    auto *disabled_source = disabled_window->findChild<QPlainTextEdit *>();
    expect(disabled_source && !disabled_window->findChild<QWidget *>("selectionTranslation"),
           "disabling automatic translation did not remove the selection pane");
    disabled_source->selectAll();
    expect(disabled_source->textCursor().hasSelection(), "disabling translation prevented selecting recognized text");
    disabled_window->close();
    settings.save();
}

void test_translation_service(const QString &model, int port) {
    DesktopTranslationSettings managed;
    managed.model = model;
    managed.listen_port = port;
    auto settings = DesktopSettings::load();
    settings.translation = managed;
    DesktopJobs owner;
    DesktopSettingsDialog dialog(settings, owner);
    dialog.findChild<QListWidget *>("settingsNavigation")->setCurrentRow(1);
    dialog.show();
    dialog.start_service();
    expect(wait_for_service_status(dialog, QStringLiteral("服务就绪"), 40000), "managed model was not reported ready");

    TranslationService client(nullptr);
    bool occupied_port_rejected = false;
    try {
        client.prepare(managed);
    } catch (const std::runtime_error &error) {
        occupied_port_rejected = QString::fromUtf8(error.what()).contains(QStringLiteral("无法使用监听端口"));
    }
    expect(occupied_port_rejected, "managed startup accepted another process on its port");
    const auto translator = TranslationEngine::local(static_cast<std::uint16_t>(port));
    const auto words = translator.translate({"Branch", "简体中文", "This is a Git repository."});
    expect(words.find("分支") != std::string::npos, "managed service did not translate the text");
}

struct Result {
    QString text;
    QString error;
    QImage image;
};

Result run_job(DesktopJobs &jobs, const QImage &image, DesktopTask task, const DesktopSettings &settings) {
    QEventLoop loop;
    Result result;
    bool completed = false;
    const auto connection = QObject::connect(&jobs, &DesktopJobs::completed, &loop,
        [&](const QString &text, const QString &error, const QImage &translated, qsizetype) {
            result = {text, error, translated};
            completed = true;
            loop.quit();
        });
    expect(jobs.submit(image, task, settings), "worker rejected the first request");
    expect(!jobs.submit(image, task, settings), "worker accepted a concurrent request");
    QTimer::singleShot(90000, &loop, &QEventLoop::quit);
    loop.exec();
    QObject::disconnect(connection);
    expect(completed, "background job timed out");
    if (!result.error.isEmpty()) {
        throw std::runtime_error(result.error.toStdString());
    }
    return result;
}

void capture_readme_screens(const QString &project_path) {
    const QDir project(project_path);
    const QDir media(project.filePath("assets/doc_media"));
    QImage card(608, 300, QImage::Format_RGB32);
    card.fill(QColor("#ffffff"));
    QPainter card_painter(&card);
    card_painter.setRenderHint(QPainter::TextAntialiasing);
    card_painter.setPen(QColor("#203450"));
    QFont heading("Segoe UI");
    heading.setPixelSize(34);
    heading.setBold(true);
    card_painter.setFont(heading);
    card_painter.drawText(44, 78, "Release checklist");
    card_painter.fillRect(44, 104, 520, 2, QColor("#d6e3f4"));
    QFont body("Segoe UI");
    body.setPixelSize(25);
    card_painter.setFont(body);
    card_painter.drawText(44, 152, "1. Run the tests.");
    card_painter.drawText(44, 204, "2. Review the changes.");
    card_painter.drawText(44, 256, "3. Publish the new version.");
    card_painter.end();

    {
        QImage background(1000, 436, QImage::Format_RGB32);
        background.fill(QColor("#f1f5fb"));
        QPainter painter(&background);
        painter.fillRect(72, 24, 856, 344, QColor("#e6edf7"));
        const QPoint image_origin(196, 46);
        painter.drawImage(image_origin, card);
        painter.end();

        CaptureOverlay overlay(*QApplication::primaryScreen(), background, CaptureColorFormat::rgb);
        overlay.setAttribute(Qt::WA_DeleteOnClose, false);
        overlay.setGeometry(0, 0, background.width(), background.height());
        overlay.show();
        drag_widget(overlay, image_origin, image_origin + QPoint(card.width() - 1, card.height() - 1));
        auto *capture_toolbar = overlay.findChild<CapturePanel *>();
        expect(capture_toolbar, "the capture demo toolbar did not open");
        panel_button(*capture_toolbar, QStringLiteral("编辑"))->click();
        auto *editor = overlay.findChild<QWidget *>("captureAnnotation");
        expect(editor, "the capture demo annotation editor did not open");
        auto *canvas = editor->findChild<QWidget *>("annotationCanvas");
        auto *toolbar = editor->findChild<QWidget *>("captureAnnotationToolbar");
        expect(canvas && toolbar, "the capture demo annotation controls are missing");
            auto *width = toolbar->findChild<QSlider *>("annotationWidth");
        expect(width, "the capture demo width control is missing");
        panel_button(*toolbar, QStringLiteral("矩形"))->click();
        width->setValue(3);
        drag_widget(*canvas, {28, 174}, {333, 218});
        panel_button(*toolbar, QStringLiteral("箭头"))->click();
        drag_widget(*canvas, {440, 151}, {350, 195});
        panel_button(*toolbar, QStringLiteral("画笔"))->click();
        QApplication::processEvents();
        expect(overlay.grab().save(media.filePath("capture-annotation.png")), "could not save the capture demo");
    }

    const QTemporaryDir source;
    expect(source.isValid(), "cannot create a temporary demo source directory");
    const auto image_path = source.filePath("release-checklist.png");
    expect(card.save(image_path), "cannot save the demo source image");
    auto settings = DesktopSettings::load();
    settings.backend = DesktopOcrBackend::local;
    settings.device = OcrExecutionProvider::cpu;
    settings.detector = project.filePath("assets/models/PP-OCRv5_server_det_infer.onnx");
    settings.recognizer = project.filePath("assets/models/PP-OCRv5_server_rec_infer.onnx");
    settings.dictionary = project.filePath("assets/models/ppocrv5_dict.txt");
    settings.language = QStringLiteral("简体中文");
    settings.translation = {17861,
                            project.filePath("assets/models/translation/Hy-MT3-1.8B-Q4_K_M.gguf")};
    DesktopJobs jobs;
    ImageSelectionWindow workbench;
    workbench.resize(1080, 432);
    workbench.show();
    workbench.load_image(image_path);
    QEventLoop loop;
    bool completed = false;
    QString error;
    QObject::connect(&workbench, &ImageSelectionWindow::task_requested, &loop,
                     [&](DesktopTask task, const QImage &image) {
        expect(jobs.submit(image, task, settings), "cannot launch the demo translation");
        workbench.begin_task(task);
    });
    QObject::connect(&jobs, &DesktopJobs::completed, &loop,
                     [&](const QString &text, const QString &failure, const QImage &image, qsizetype skipped) {
        completed = !image.isNull();
        error = failure;
        if (completed) {
            workbench.show_result(DesktopTask::translate_image, QStringLiteral("翻译结果"), text, image, skipped);
        }
        QTextStream(stdout) << text << "\nSkipped: " << skipped << Qt::endl;
        loop.quit();
    });
    panel_button(workbench, QStringLiteral("译图"))->click();
    QTimer::singleShot(90000, &loop, &QEventLoop::quit);
    loop.exec();
    if (!error.isEmpty()) {
        throw std::runtime_error(error.toStdString());
    }
    expect(completed, "the real demo translation did not complete");
    QApplication::processEvents();
    expect(workbench.grab().save(media.filePath("image-workbench.png")), "could not save the workbench demo");
}

} // namespace

int main(int argc, char **argv) try {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const QTemporaryDir settings_directory;
    expect(settings_directory.isValid(), "cannot isolate desktop test settings");
    app.setOrganizationName("Akatini");
    app.setApplicationName("ak_ocr_desktop_test");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_directory.path());
    QTextStream out(stdout);
    const auto args = app.arguments();
    if (args.size() == 3 && args[1] == "--readme-screens") {
        capture_readme_screens(args[2]);
        return 0;
    }
    if (args.size() == 2 && args[1] == "--clear-pins") {
        test_clear_pinned_images();
        out << "PASS: tray clears pins and inline annotation without closing other windows\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--image-text") {
        test_image_text_tool();
        out << "PASS: live text color, transparent multiline input, frame transforms, history and pin export\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--pin-zoom") {
        test_pinned_image_controls(true);
        test_pinned_image_annotation(true);
        out << "PASS: pin zoom, dragging and inline annotation on " << app.platformName() << '\n';
        return 0;
    }
    if (args.size() == 2 && args[1] == "--pin-screens") {
        test_pinned_image_drag_across_screens();
        out << "PASS: pin dragging follows the pointer across adjacent screens\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--magnifier") {
        test_hold_shortcut_state();
        test_magnifier_settings();
        test_desktop_magnifier();
        test_magnifier_hold();
        test_magnifier_toggle();
        out << "PASS: magnifier settings, pixel sampling, cursor follow, hold delay, release and Alt+T toggle on "
            << app.platformName() << '\n';
        return 0;
    }
    if (args.size() == 2 && args[1] == "--theme") {
        test_desktop_theme();
        test_theme_surfaces();
        out << "PASS: light, dark and system themes across settings, capture, workbench and annotation\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--settings") {
        test_restore_settings_from_tray();
        test_settings_save_feedback();
        test_desktop_theme();
        test_theme_surfaces();
        test_initial_model_paths_are_empty();
        test_ocr_settings();
        test_service_status();
        test_capture_shortcut();
        out << "PASS: settings navigation, theme preview, providers, service status and capture preferences\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--workbench") {
        test_image_selection();
        out << "PASS: workbench actions, comparison, staging and history\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--capture-tools") {
        test_capture();
        test_compact_capture_toolbar();
        test_capture_annotation();
        test_annotation_width();
        test_annotation_handles();
        test_translated_result_annotation();
        out << "PASS: capture actions, editing and shape controls\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--capture-pointer") {
        test_capture_pointer_keys();
        out << "PASS: screenshot arrow keys move and sample a physical pixel on every screen\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--capture-window") {
        test_capture_window_selection();
        test_capture_native_windows();
        out << "PASS: window hover, click, manual drag and native window frames on "
            << QApplication::screens().size() << " screens\n";
        return 0;
    }
    if (args.size() == 2 && args[1] == "--translation-layout") {
        test_translation_layout();
        test_translation_protects_leading_graphic();
        test_long_translation_fits();
        test_translation_near_angled_text();
        out << "PASS: translated prose, lists, file names, leading graphics and rotated neighbors\n";
        return 0;
    }
    test_capture();
    test_capture_window_selection();
    test_capture_native_windows();
    test_capture_color_picker();
    test_capture_multiple_screens();
    test_capture_pointer_keys();
    test_compact_capture_toolbar();
    test_capture_annotation();
    test_image_selection();
    test_annotation_width();
    test_annotation_handles();
    test_pinned_image_controls();
    test_pinned_image_annotation();
    test_pinned_image_glow();
    test_pinned_image_drag_across_screens();
    test_clear_pinned_images();
    test_image_text_tool();
    test_service_status();
    test_selection_translation();
    test_restore_settings_from_tray();
    test_settings_save_feedback();
    test_desktop_theme();
    test_theme_surfaces();
    test_ocr_config_migration();
    test_initial_model_paths_are_empty();
    test_ocr_settings();
    test_capture_shortcut();
    test_hold_shortcut_state();
    test_magnifier_settings();
    test_desktop_magnifier();
    test_magnifier_hold();
    test_magnifier_toggle();
    test_capture_task_feedback();
    test_result_viewer();
    test_translated_result_annotation();
    out << "PASS: Qt capture, shortcuts, image selection, annotation, pin controls, translation status, OCR settings and text zoom\n";
    test_long_translation_fits();
    test_translation_near_angled_text();
    test_translation_layout();
    test_translation_protects_leading_graphic();
    out << "PASS: long translations shrink to fit without altering the next line\n";

    if (args.size() == 1) {
        return 0;
    }
    if (args[1] == "--service") {
        expect(args.size() == 3 || args.size() == 4, "usage: ak_ocr_desktop_test --service GGUF_MODEL [PORT]");
        const int port = args.size() == 4 ? args[3].toInt() : DesktopTranslationSettings::default_port;
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));
        test_translation_service(args[2], port);
        out << "PASS: bundled translation and occupied port check\n";
        return 0;
    }
    expect(args.size() == 3 || args.size() == 5,
           "usage: ak_ocr_desktop_test [IMAGE OCR_MODELS [PORT GGUF_MODEL]]");
    const QImage image(args[1]);
    expect(!image.isNull(), "cannot open the test image");
    auto settings = DesktopSettings::load();
    settings.backend = DesktopOcrBackend::local;
    settings.device = OcrExecutionProvider::cpu;
    const QDir models(args[2]);
    settings.detector = models.filePath("PP-OCRv5_server_det_infer.onnx");
    settings.recognizer = models.filePath("PP-OCRv5_server_rec_infer.onnx");
    settings.dictionary = models.filePath("ppocrv5_dict.txt");
    settings.language = QStringLiteral("简体中文");
    DesktopJobs jobs;
    const auto recognized = run_job(jobs, image, DesktopTask::recognize, settings);
    expect(recognized.text.contains("Branch"), "expected Branch in OCR output");
    out << "PASS: desktop OCR worker\n" << Qt::flush;
    if (args.size() == 5) {
        settings.translation = {args[3].toInt(), args[4]};
        const auto words = run_job(jobs, image, DesktopTask::translate_text, settings);
        expect(words.text.contains(QStringLiteral("分支")), "expected a contextual translation of Branch");
        const auto translated = run_job(jobs, image, DesktopTask::translate_image, settings);
        expect(translated.text.contains(QStringLiteral("分支")) && translated.image.size() == image.size() &&
               translated.image != image, "expected translated text and an edited image");
        out << "PASS: automatic translation service, text translation and translated image\n";
    }
    return 0;
} catch (const std::exception &error) {
    QTextStream(stderr) << "Desktop test failed: " << QString::fromUtf8(error.what()) << Qt::endl;
    return 1;
}
