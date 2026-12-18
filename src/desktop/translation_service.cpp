#include "translation_service.h"

#include "desktop_settings.h"

#include <QtCore/qt_windows.h>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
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
#include <utility>

namespace {

QString bundled_server_path() {
    return QDir(QCoreApplication::applicationDirPath()).filePath("llama-server/llama-server.exe");
}

void get_status(QNetworkAccessManager &client, QObject &context, int port, const QString &path,
                std::function<void(QJsonObject)> finished) {
    QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1%2").arg(port).arg(path)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(800);
    auto *reply = client.get(request);
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    QObject::connect(reply, &QNetworkReply::finished, &context, [reply, finished = std::move(finished)] {
        QJsonObject document;
        if (reply->error() == QNetworkReply::NoError &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            document = QJsonDocument::fromJson(reply->readAll()).object();
        }
        finished(document);
    });
    QTimer::singleShot(1000, reply, [reply] {
        if (!reply->isFinished()) {
            reply->abort();
        }
    });
}

bool model_ready(int port, const QString &alias) {
    QNetworkAccessManager client;
    QEventLoop loop;
    bool ready = false;
    TranslationService::probe(client, loop, port, alias, [&](bool result) {
        ready = result;
        loop.quit();
    });
    loop.exec();
    return ready;
}

QString startup_error(QString message, const QByteArray &log) {
    const auto details = QString::fromUtf8(log).trimmed();
    if (!details.isEmpty()) {
        message += "\n\n" + details;
    }
    return message;
}

} // namespace

void TranslationService::probe(QNetworkAccessManager &client, QObject &context, int port, const QString &alias,
                               std::function<void(bool)> finished) {
    client.setProxy(QNetworkProxy::NoProxy);
    get_status(client, context, port, "/health", [&client, &context, port, alias, finished = std::move(finished)]
               (const QJsonObject &health) {
        const bool healthy = health.value("status").toString() == "ok";
        if (!healthy) {
            finished(false);
            return;
        }
        // Verify that the responding server was started for this model by this app.
        get_status(client, context, port, "/v1/models", [alias, finished](const QJsonObject &response) {
            const auto models = response.value("data").toArray();
            for (const auto &model : models) {
                if (model.toObject().value("id").toString() == alias) {
                    finished(true);
                    return;
                }
            }
            finished(false);
        });
    });
}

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

QString TranslationService::configuration_error(const DesktopTranslationSettings &options) {
    if (options.listen_port < 1 || options.listen_port > 65535) {
        return tr("翻译服务端口超出范围。");
    }
    QFile model(options.model);
    if (!QFileInfo(options.model).isFile() || !model.open(QIODevice::ReadOnly) || model.read(4) != "GGUF") {
        return tr("请在设置中选择可用的 GGUF 翻译模型。");
    }
    if (!QFileInfo(bundled_server_path()).isFile()) {
        return tr("缺少应用自带的 llama-server.exe。");
    }
    return {};
}

std::uint16_t TranslationService::prepare(const DesktopTranslationSettings &options) {
    if (const auto error = configuration_error(options); !error.isEmpty()) {
        throw std::invalid_argument(error.toStdString());
    }
    const int port = options.listen_port;
    const QFileInfo executable(bundled_server_path());
    const auto model_path = QFileInfo(options.model).canonicalFilePath();
    if (process_.state() != QProcess::NotRunning &&
        (model_path != model_ || port != port_)) {
        stop();
    }
    if (process_.state() == QProcess::NotRunning) {
        QTcpSocket port_check;
        port_check.setProxy(QNetworkProxy::NoProxy);
        if (!port_check.bind(QHostAddress::LocalHost, static_cast<quint16>(port), QAbstractSocket::DontShareAddress)) {
            throw std::runtime_error(tr("无法使用监听端口 %1，请换一个端口。%2").arg(port)
                                         .arg(port_check.errorString()).toStdString());
        }
        port_check.close();
        model_ = model_path;
        port_ = port;
        alias_ = "ak-ocr-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        startup_log_.clear();
        process_.setWorkingDirectory(executable.absolutePath());
        process_.start(executable.absoluteFilePath(), {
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
