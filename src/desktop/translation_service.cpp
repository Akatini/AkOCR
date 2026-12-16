#include "translation_service.h"

#include "desktop_settings.h"

#include <QtCore/qt_windows.h>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <stdexcept>

namespace {

QJsonObject get_status(int port, const QString &path) {
    QNetworkAccessManager client;
    client.setProxy(QNetworkProxy::NoProxy);
    QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1%2").arg(port).arg(path)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(800);
    auto *reply = client.get(request);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(1000, &loop, &QEventLoop::quit);
    if (!reply->isFinished()) {
        loop.exec();
    }
    if (!reply->isFinished() || reply->error() != QNetworkReply::NoError ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
        return {};
    }
    return QJsonDocument::fromJson(reply->readAll()).object();
}

bool model_ready(int port, const QString &alias) {
    if (get_status(port, "/health").value("status").toString() != "ok") {
        return false;
    }
    if (alias.isEmpty()) {
        return true;
    }
    // Verify that the responding server was started for this model by this app.
    const auto models = get_status(port, "/v1/models").value("data").toArray();
    for (const auto &model : models) {
        if (model.toObject().value("id").toString() == alias) {
            return true;
        }
    }
    return false;
}

QString startup_error(QString message, const QByteArray &log) {
    const auto details = QString::fromUtf8(log).trimmed();
    if (!details.isEmpty()) {
        message += "\n\n" + details;
    }
    return message;
}

} // namespace

TranslationService::TranslationService(QObject *parent) : QObject(parent) {
    process_.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
    });
    process_.setStandardOutputFile(QProcess::nullDevice());
    connect(&process_, &QProcess::readyReadStandardError, this, [this] {
        startup_log_ = (startup_log_ + process_.readAllStandardError()).right(2048);
    });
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

std::uint16_t TranslationService::prepare(const DesktopTranslationSettings &options) {
    const bool managed = options.mode == DesktopTranslationMode::managed;
    const int port = managed ? options.listen_port : options.existing_port;
    if (port < 1 || port > 65535) {
        throw std::invalid_argument("翻译服务端口超出范围");
    }
    if (!managed) {
        stop();
        if (!model_ready(port, {})) {
            throw std::runtime_error(tr("无法连接本机翻译服务（127.0.0.1:%1），请检查服务是否已启动。")
                                         .arg(port).toStdString());
        }
        return static_cast<std::uint16_t>(port);
    }
    if (!QFileInfo(options.model).isFile()) {
        throw std::invalid_argument("请在设置中选择要启动的 GGUF 翻译模型。");
    }
    const QDir app_directory(QCoreApplication::applicationDirPath());
    const QFileInfo executable = options.executable.isEmpty()
        ? QFileInfo(app_directory.filePath("llama-server/llama-server.exe")) : QFileInfo(options.executable);
    if (!executable.isFile()) {
        throw std::invalid_argument("找不到 llama-server.exe。请在设置中选择服务程序，或检查随应用提供的 llama-server 目录。");
    }
    const auto executable_path = executable.canonicalFilePath();
    const auto model_path = QFileInfo(options.model).canonicalFilePath();
    if (process_.state() != QProcess::NotRunning &&
        (executable_path != executable_ || model_path != model_ || port != port_)) {
        stop();
    }
    if (process_.state() == QProcess::NotRunning) {
        QTcpSocket port_check;
        if (!port_check.bind(QHostAddress::LocalHost, static_cast<quint16>(port), QAbstractSocket::DontShareAddress)) {
            throw std::runtime_error(tr("无法使用监听端口 %1，请换一个端口。%2").arg(port)
                                         .arg(port_check.errorString()).toStdString());
        }
        port_check.close();
        executable_ = executable_path;
        model_ = model_path;
        port_ = port;
        alias_ = "ak-ocr-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        startup_log_.clear();
        process_.setWorkingDirectory(QFileInfo(executable_).absolutePath());
        process_.start(executable_, {
            "-m", model_, "--host", "127.0.0.1", "--port", QString::number(port_), "--alias", alias_,
            "--no-webui", "--reasoning", "off", "-np", "1", "-c", "4096"
        });
        if (!process_.waitForStarted(5000)) {
            const auto message = tr("无法启动本地翻译服务。%1").arg(process_.errorString());
            stop();
            throw std::runtime_error(message.toStdString());
        }
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 120000 && !QThread::currentThread()->isInterruptionRequested()) {
        if (process_.state() != QProcess::NotRunning && model_ready(port_, alias_)) {
            return static_cast<std::uint16_t>(port_);
        }
        if (process_.state() == QProcess::NotRunning || process_.waitForFinished(150)) {
            throw std::runtime_error(startup_error(tr("本地翻译服务已退出，请检查模型和监听端口。"), startup_log_)
                                         .toStdString());
        }
    }
    stop();
    throw std::runtime_error(startup_error(tr("本地翻译服务未就绪。"), startup_log_).toStdString());
}
