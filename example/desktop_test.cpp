#include <QApplication>
#include <QEventLoop>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QTextStream>
#include <QTimer>

#include <stdexcept>
#include <utility>

#include "capture_overlay.h"
#include "capture_panel.h"
#include "desktop_jobs.h"
#include "translation_service.h"
#include "translation/engine.h"

namespace {

void expect(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_capture() {
    QImage screen(240, 160, QImage::Format_RGB32);
    screen.fill(Qt::blue);
    screen.setPixelColor(40, 20, Qt::red);
    auto *primary = QApplication::primaryScreen();
    expect(primary != nullptr, "Qt did not create a test screen");
    CaptureOverlay overlay(*primary, screen);
    overlay.setAttribute(Qt::WA_DeleteOnClose, false);
    overlay.resize(120, 80);
    QImage result;
    QObject::connect(&overlay, &CaptureOverlay::captured, &overlay, [&](const QImage &image, const QRect &) {
        result = image;
    });
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(20, 10), QPointF(20, 10), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(59, 29), QPointF(59, 29), Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&overlay, &press);
    QApplication::sendEvent(&overlay, &release);
    expect(result.size() == QSize(80, 40), "selection did not map from logical to physical pixels");
    expect(result.pixelColor(0, 0) == QColor(Qt::red), "selection started at the wrong physical pixel");
}

void test_panel() {
    const QImage image(200, 100, QImage::Format_RGB32);
    const QRect area(20, 20, 200, 100);
    CapturePanel panel(image, area);
    const auto buttons = panel.findChildren<QPushButton *>();
    DesktopTask task = DesktopTask::recognize;
    int activated = 0;
    QObject::connect(&panel, &CapturePanel::task_requested, &panel, [&](DesktopTask value) {
        task = value;
        ++activated;
    });
    for (auto *button : buttons) {
        if (button->text() == QStringLiteral("译图")) {
            button->click();
            expect(task == DesktopTask::translate_image && activated == 1, "translated-image action did not dispatch");
            panel.set_busy(true);
            button->click();
            expect(activated == 1, "busy panel accepted a second job");
            panel.set_busy(false);
            expect(button->isEnabled(), "completed panel did not re-enable actions");
            return;
        }
    }
    throw std::runtime_error("translated-image action is missing");
}

void test_translation_service(const QString &model, int port) {
    DesktopTranslationSettings managed;
    managed.model = model;
    managed.listen_port = port;
    TranslationService owner(nullptr);
    expect(owner.prepare(managed) == port, "bundled service did not start on the selected port");
    expect(owner.prepare(managed) == port, "managed service was not reused");

    TranslationService client(nullptr);
    auto existing = managed;
    existing.mode = DesktopTranslationMode::existing;
    existing.existing_port = port;
    expect(client.prepare(existing) == port, "could not connect in existing service mode");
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

} // namespace

int main(int argc, char **argv) try {
    QApplication app(argc, argv);
    QTextStream out(stdout);
    test_capture();
    test_panel();
    out << "PASS: Qt capture coordinates and toolbar actions\n";

    const auto args = app.arguments();
    if (args.size() == 1) {
        return 0;
    }
    if (args[1] == "--service") {
        expect(args.size() == 3 || args.size() == 4, "usage: ak_ocr_desktop_test --service GGUF_MODEL [PORT]");
        const int port = args.size() == 4 ? args[3].toInt() : DesktopTranslationSettings::default_port;
        test_translation_service(args[2], port);
        out << "PASS: bundled translation, external connection and occupied port check\n";
        return 0;
    }
    expect(args.size() == 3 || args.size() == 6,
           "usage: ak_ocr_desktop_test [IMAGE OCR_MODELS [PORT LLAMA_SERVER GGUF_MODEL]]");
    const QImage image(args[1]);
    expect(!image.isNull(), "cannot open the test image");
    auto settings = DesktopSettings::load();
    settings.backend = DesktopOcrBackend::local;
    settings.device = OcrExecutionProvider::cpu;
    settings.models = args[2];
    settings.language = QStringLiteral("简体中文");
    DesktopJobs jobs;
    const auto recognized = run_job(jobs, image, DesktopTask::recognize, settings);
    expect(recognized.text.contains("Branch"), "expected Branch in OCR output");
    out << "PASS: desktop OCR worker\n" << Qt::flush;
    if (args.size() == 6) {
        settings.translation = {DesktopTranslationMode::managed, args[3].toInt(),
                                DesktopTranslationSettings::default_port, args[4], args[5]};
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
