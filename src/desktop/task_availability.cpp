#include "task_availability.h"

#include "config/yaml_config_store.h"
#include "config/translation_yaml_store.h"
#include "desktop_jobs.h"
#include "multimodal/chat_completions_client.h"
#include "tencent/ocr_client.h"
#include "translation_service.h"

#include <QFileInfo>
#include <QObject>
#include <QStringList>

#include <exception>
#include <string_view>

namespace {

bool available_file(const QString &path) {
    const QFileInfo file(path);
    return file.isFile() && file.isReadable() && file.size() > 0;
}

QString cloud_reason(const DesktopSettings &settings) {
    const auto name = settings.provider.toStdString();
    const bool tencent = settings.backend == DesktopOcrBackend::cloud_ocr;
    if (name.empty()) {
        return tencent ? QObject::tr("请选择 OCR 供应商。") : QObject::tr("请选择多模态接口协议。");
    }
    const std::filesystem::path directory(settings.config.toStdWString());
    OcrProvidersConfig providers;
    try {
        providers = load_ocr_providers_config(directory);
    } catch (const std::exception &error) {
        const std::string_view message(error.what());
        if (message.find(".base_url") != std::string_view::npos || message.find("HTTPS base URL") != std::string_view::npos ||
            message.find(".host") != std::string_view::npos) {
            return QObject::tr("请检查 OCR 接口地址。");
        }
        if (message.find(".model") != std::string_view::npos) {
            return QObject::tr("请填写多模态 OCR 模型名。");
        }
        return QObject::tr("OCR 接口配置不可用，请检查 YAML。");
    }
    OcrConfig credentials;
    try {
        credentials = load_ocr_config(directory);
    } catch (const std::exception &) {
        return QObject::tr("OCR 密钥配置不可用，请检查 YAML。");
    }

    if (tencent) {
        const auto provider = providers.ocr_services.find(name);
        const auto instance = credentials.ocr_services.find(name);
        if (provider == providers.ocr_services.end()) {
            return QObject::tr("缺少所选 OCR 供应商的接口配置。");
        }
        if (instance == credentials.ocr_services.end() || instance->second.secret_id.empty() ||
            instance->second.secret_key.empty()) {
            return QObject::tr("请填写腾讯云 OCR 的 SecretId 和 SecretKey。");
        }
        try {
            const TencentOcrClient client(instance->second, provider->second);
        } catch (const std::exception &) {
            return QObject::tr("请检查腾讯云 OCR 的接口参数和密钥。");
        }
    } else {
        const auto provider = providers.multimodal.find(name);
        const auto instance = credentials.multimodal.find(name);
        if (provider == providers.multimodal.end()) {
            return QObject::tr("缺少多模态 OCR 接口配置，请填写地址和模型名。");
        }
        if (instance == credentials.multimodal.end() || instance->second.api_key.empty()) {
            return QObject::tr("请填写多模态 OCR 的 API Key。");
        }
        try {
            const ChatCompletionsClient client(instance->second, provider->second);
        } catch (const std::exception &error) {
            if (std::string_view(error.what()).find("API key belongs") != std::string_view::npos) {
                return QObject::tr("请填写与当前接口地址匹配的 API Key。");
            }
            return QObject::tr("请检查多模态 OCR 的接口参数和 API Key。");
        }
        if (settings.backend == DesktopOcrBackend::multimodal_with_detector && !available_file(settings.detector)) {
            return QObject::tr("请在设置中选择可用的检测模型（DET）。");
        }
    }
    return {};
}

} // namespace

QString TaskAvailability::reason(DesktopTask task) const {
    return !ocr.isEmpty() || task == DesktopTask::recognize ? ocr : translation;
}

TaskAvailability check_task_availability(const DesktopSettings &settings) {
    TaskAvailability availability;
    if (settings.backend == DesktopOcrBackend::local) {
        QStringList missing;
        if (!available_file(settings.detector)) missing << QObject::tr("检测模型（DET）");
        if (!available_file(settings.recognizer)) missing << QObject::tr("识别模型（REC）");
        if (!available_file(settings.dictionary)) missing << QObject::tr("识别字典");
        if (!missing.isEmpty()) {
            availability.ocr = QObject::tr("请在设置中补齐可用文件：%1。").arg(missing.join(QObject::tr("、")));
        }
    } else {
        availability.ocr = cloud_reason(settings);
    }
    if (settings.language.trimmed().isEmpty()) {
        availability.translation = QObject::tr("请选择翻译目标语言。");
    } else {
        availability.translation = translation_configuration_error(settings);
    }
    return availability;
}

QString translation_configuration_error(const DesktopSettings &settings) {
    if (settings.translation.backend == DesktopTranslationBackend::local) {
        return TranslationService::configuration_error(settings.translation);
    }
    const TranslationYamlStore store(std::filesystem::path(settings.config.toStdWString()));
    if (settings.translation.backend == DesktopTranslationBackend::language_model) {
        const auto protocol = settings.translation.protocol.toStdString();
        ModelApiProviderConfig provider;
        try {
            provider = store.model_provider(protocol);
        } catch (const std::exception &) {
            return QObject::tr("请检查翻译接口地址和模型名。");
        }
        try {
            const auto credentials = store.model_credentials(protocol);
            if (credentials.api_key.empty()) {
                return QObject::tr("请填写大模型翻译的 API Key。");
            }
            const net::ModelApi api(credentials, provider);
        } catch (const std::exception &) {
            return QObject::tr("请检查大模型翻译的 API Key 和超时设置。");
        }
        return {};
    }
    const auto name = settings.translation.provider.toStdString();
    if (name.empty()) {
        return QObject::tr("请选择云翻译供应商。");
    }
    TencentTranslationProviderConfig provider;
    try {
        provider = store.provider(name);
    } catch (const std::exception &) {
        return QObject::tr("请检查云翻译的供应商配置。");
    }
    TencentTranslationConfig credentials;
    try {
        credentials = store.credentials(name);
    } catch (const std::exception &) {
        return QObject::tr("请检查云翻译的密钥配置。");
    }
    if (credentials.secret_id.empty() || credentials.secret_key.empty()) {
        return QObject::tr("请填写腾讯云文本翻译的 SecretId 和 SecretKey。");
    }
    try {
        const TencentTranslationBackend backend(std::move(credentials), std::move(provider));
    } catch (const std::exception &error) {
        return QString::fromUtf8(error.what());
    }
    return {};
}
