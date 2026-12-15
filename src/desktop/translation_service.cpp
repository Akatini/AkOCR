#include "translation_service.h"

#include "desktop_settings.h"

#include <QtCore/qt_windows.h>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QThread>
#include <QTimer>

#include <stdexcept>

namespace {

bool ready(int port) {
    QNetworkAccessManager client;
    client.setProxy(QNetworkProxy::NoProxy);
    QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1/health").arg(port)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(800);
    auto *reply = client.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(1000, &loop, &QEventLoop::quit);
    if (!reply->isFinished()) {
        loop.exec();
    }
    return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
}

} // namespace

TranslationService::TranslationService(QObject *parent) : QObject(parent) {
    process_.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
    });
    process_.setStandardOutputFile(QProcess::nullDevice());
    process_.setStandardErrorFile(QProcess::nullDevice());
}

TranslationService::~TranslationService() {
    stop();
}

void TranslationService::stop() {
    if (process_.state() != QProcess::NotRunning) {
        process_.kill();
        process_.waitForFinished(3000);
    }
}

void TranslationService::prepare(const DesktopSettings &options) {
    const auto &executable = options.translation_executable;
    const auto &model = options.translation_model;
    if (process_.state() != QProcess::NotRunning &&
        (executable != executable_ || model != model_ || options.port != port_)) {
        stop();
    }
    // Without an executable configured, the caller supplies an external service.
    if (executable.isEmpty() || ready(options.port)) {
        return;
    }
    if (!QFileInfo(executable).isFile() || !QFileInfo(model).isFile()) {
        throw std::invalid_argument("请在设置中选择 llama-server.exe 和 GGUF 模型");
    }

    if (process_.state() == QProcess::NotRunning) {
        executable_ = executable;
        model_ = model;
        port_ = options.port;
        process_.setWorkingDirectory(QFileInfo(executable).absolutePath());
        process_.start(QFileInfo(executable).absoluteFilePath(), {
            "-m", QFileInfo(model).absoluteFilePath(), "--host", "127.0.0.1", "--port", QString::number(port_),
            "--no-webui", "--reasoning", "off", "-np", "1", "-c", "4096"
        });
        if (!process_.waitForStarted(5000)) {
            throw std::runtime_error("无法启动本地翻译服务: " + process_.errorString().toStdString());
        }
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 30000 && !QThread::currentThread()->isInterruptionRequested()) {
        if (ready(port_)) {
            return;
        }
        if (process_.state() == QProcess::NotRunning) {
            throw std::runtime_error("本地翻译服务启动失败，请检查模型和端口");
        }
        QThread::msleep(150);
    }
    stop();
    throw std::runtime_error("本地翻译服务未就绪");
}
