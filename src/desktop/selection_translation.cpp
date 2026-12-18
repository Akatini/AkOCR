#include "selection_translation.h"

#include "config/translation_yaml_store.h"
#include "desktop_settings.h"
#include "progress_spinner.h"
#include "task_availability.h"
#include "translation/engine.h"
#include "translation/local_backend.h"
#include "translation/model_backend.h"
#include "translation/text_policy.h"
#include "zoomable_text_edit.h"

#include <QLabel>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QSplitter>
#include <QVBoxLayout>

#include <exception>
#include <utility>

SelectionTranslation::SelectionTranslation(QPlainTextEdit &source, PrepareService prepare_service, QWidget *parent)
    : QWidget(parent), source_(source), prepare_service_(std::move(prepare_service)), loading_(new QWidget(this)),
      output_(new ZoomableTextEdit({}, this)) {
    setObjectName("selectionTranslation");
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *loading_layout = new QVBoxLayout(loading_);
    loading_->setObjectName("selectionTranslationLoading");
    loading_layout->addStretch();
    loading_layout->addWidget(new ProgressSpinner(loading_), 0, Qt::AlignHCenter);
    loading_layout->addWidget(new QLabel(tr("正在翻译…"), loading_), 0, Qt::AlignHCenter);
    loading_layout->addStretch();
    layout->addWidget(loading_, 1);
    output_->setReadOnly(true);
    output_->setObjectName("selectionTranslationText");
    output_->setAccessibleName(tr("选区译文"));
    layout->addWidget(output_, 1);
    network_.setProxy(QNetworkProxy::NoProxy);
    debounce_.setSingleShot(true);
    debounce_.setInterval(220);
    connect(&debounce_, &QTimer::timeout, this, &SelectionTranslation::translate_selection);
    connect(&source_, &QPlainTextEdit::selectionChanged, this, &SelectionTranslation::selection_changed);
}

SelectionTranslation::~SelectionTranslation() {
    cancel_request();
}

void SelectionTranslation::selection_changed() {
    auto text = source_.textCursor().selectedText();
    text.replace(QChar::ParagraphSeparator, '\n');
    text.replace(QChar::LineSeparator, '\n');
    text = text.trimmed();
    if (text == selection_) {
        return;
    }
    ++revision_;
    debounce_.stop();
    cancel_request();
    selection_ = std::move(text);
    if (selection_.isEmpty()) {
        hide();
        return;
    }
    output_->clear();
    output_->hide();
    loading_->show();
    const bool opening = isHidden();
    show();
    if (opening) {
        auto *splitter = qobject_cast<QSplitter *>(parentWidget());
        if (splitter) {
            splitter->setSizes({splitter->width() / 2, splitter->width() / 2});
        }
    }
    debounce_.start();
}

void SelectionTranslation::translate_selection() {
    if (preparing_) {
        return;
    }
    const auto settings = DesktopSettings::load();
    if (translation_text::can_keep_original(selection_.toStdString(), settings.language.toStdString())) {
        show_text(selection_);
        return;
    }
    if (settings.translation.backend != DesktopTranslationBackend::local) {
        if (const auto reason = translation_configuration_error(settings); !reason.isEmpty()) {
            show_text(reason);
        } else {
            request_model_translation(settings);
        }
        return;
    }
    preparing_ = true;
    prepare_service_(settings.translation, *this,
        [this, revision = revision_, language = settings.language](quint16 port, const QString &error) {
            preparing_ = false;
            if (revision != revision_) {
                if (!selection_.isEmpty() && !debounce_.isActive()) {
                    translate_selection();
                }
                return;
            }
            if (!error.isEmpty()) {
                show_text(error);
                return;
            }
            request_translation(port, language);
        });
}

void SelectionTranslation::request_translation(quint16 port, const QString &language) {
    try {
        network_.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/chat/completions").arg(port)));
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=utf-8"));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(60000);
        const auto payload = LocalTranslationBackend::completion_payload({selection_.toStdString(), language.toStdString()});
        reply_ = network_.post(request, QByteArray::fromStdString(payload));
        connect(reply_, &QNetworkReply::finished, this, [this, reply = reply_] {
            reply_ = nullptr;
            reply->deleteLater();
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 200 || reply->error() != QNetworkReply::NoError) {
                show_text(tr("翻译失败。%1").arg(reply->errorString()));
                return;
            }
            try {
                auto translation = LocalTranslationBackend::completion_text(reply->readAll().toStdString());
                show_text(QString::fromStdString(translation_text::restore_term_case(selection_.toStdString(),
                                                                                   std::move(translation))));
            } catch (const std::exception &error) {
                show_text(tr("翻译失败。%1").arg(QString::fromUtf8(error.what())));
            }
        });
    } catch (const std::exception &error) {
        show_text(tr("翻译失败。%1").arg(QString::fromUtf8(error.what())));
    }
}

void SelectionTranslation::request_model_translation(const DesktopSettings &settings) {
    try {
        const TranslationYamlStore store(std::filesystem::path(settings.config.toStdWString()));
        const auto protocol = settings.translation.protocol.toStdString();
        const auto provider = store.model_provider(protocol);
        const ModelTranslationBackend backend(store.model_credentials(protocol), provider);
        const auto &api = backend.api();
        const auto &endpoint = api.endpoint();
        QUrl url;
        url.setScheme(QStringLiteral("https"));
        url.setHost(QString::fromStdWString(endpoint.host));
        url.setPort(endpoint.port);
        url.setPath(QString::fromStdWString(endpoint.path), QUrl::TolerantMode);
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(api.timeout_ms());
        for (const auto &line : QByteArray::fromStdString(api.headers()).split('\n')) {
            const auto delimiter = line.indexOf(':');
            if (delimiter > 0) {
                request.setRawHeader(line.left(delimiter), line.mid(delimiter + 1).trimmed());
            }
        }
        const auto payload = backend.payload_for({selection_.toStdString(), settings.language.toStdString()});
        network_.setProxy(QNetworkProxy::DefaultProxy);
        reply_ = network_.post(request, QByteArray::fromStdString(payload));
        connect(reply_, &QNetworkReply::finished, this, [this, reply = reply_, protocol = provider.protocol] {
            reply_ = nullptr;
            reply->deleteLater();
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toUInt();
            if (status == 0 && reply->error() != QNetworkReply::NoError) {
                show_text(tr("翻译失败。%1").arg(reply->errorString()));
                return;
            }
            try {
                auto translation = ModelTranslationBackend::response_text(protocol, status, reply->readAll().toStdString());
                show_text(QString::fromStdString(translation_text::restore_term_case(selection_.toStdString(),
                                                                                   std::move(translation))));
            } catch (const std::exception &error) {
                show_text(tr("翻译失败。%1").arg(QString::fromUtf8(error.what())));
            }
        });
    } catch (const std::exception &error) {
        show_text(tr("翻译失败。%1").arg(QString::fromUtf8(error.what())));
    }
}

void SelectionTranslation::cancel_request() {
    if (auto *reply = std::exchange(reply_, nullptr)) {
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

void SelectionTranslation::show_text(const QString &text) {
    loading_->hide();
    output_->setPlainText(text);
    output_->show();
}
