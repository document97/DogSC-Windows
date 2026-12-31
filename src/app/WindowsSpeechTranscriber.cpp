#include "WindowsSpeechTranscriber.h"
#include "core/SpeechAnalysis.h"
#include "core/SubtitleSrt.h"
#include "editor/AppPreferences.h"
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <memory>

namespace dogsc {

QJsonObject AsrAvailability::toJson() const {
    return QJsonObject{
        {QStringLiteral("whisperCliDetected"), whisperCliDetected},
        {QStringLiteral("whisperCliPath"), whisperCliPath},
        {QStringLiteral("whisperApiConfigured"), whisperApiConfigured},
        {QStringLiteral("effectiveBackend"), effectiveBackend},
        {QStringLiteral("badgeLabel"), badgeLabel},
    };
}

QString WindowsSpeechTranscriber::detectWhisperCli(const QString &configuredPath) {
    const QString trimmed = configuredPath.trimmed();
    if (!trimmed.isEmpty()) {
        const QFileInfo fi(trimmed);
        if (fi.exists() && fi.isFile())
            return fi.absoluteFilePath();
        const QString foundConfigured = QStandardPaths::findExecutable(trimmed);
        if (!foundConfigured.isEmpty())
            return foundConfigured;
    }

    static const QStringList kCandidates = {
        QStringLiteral("whisper-cli"),
        QStringLiteral("whisper-cli.exe"),
        QStringLiteral("whisper"),
        QStringLiteral("whisper.exe"),
        QStringLiteral("faster-whisper"),
        QStringLiteral("faster-whisper.exe"),
    };
    for (const QString &name : kCandidates) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

AsrAvailability WindowsSpeechTranscriber::probeAvailability(const AppPreferences *preferences) {
    AsrAvailability avail;
    const QString configuredCli = preferences ? preferences->whisperCliPath() : QString{};
    avail.whisperCliPath = detectWhisperCli(configuredCli);
    avail.whisperCliDetected = !avail.whisperCliPath.isEmpty();

    const QString apiKey = preferences ? preferences->aiApiKey() : QString{};
    const QString apiUrl =
        preferences && !preferences->asrApiUrl().isEmpty()
            ? preferences->asrApiUrl()
            : (preferences ? preferences->aiApiBaseUrl() : QString{});
    avail.whisperApiConfigured = !apiKey.isEmpty() && !apiUrl.isEmpty();

    const QString prefBackend = preferences ? preferences->asrBackend() : QStringLiteral("auto");
    if (prefBackend == QLatin1String("whisperCli") && avail.whisperCliDetected) {
        avail.effectiveBackend = QStringLiteral("whisperCli");
        avail.badgeLabel = QStringLiteral("Whisper CLI");
    } else if (prefBackend == QLatin1String("whisperApi") && avail.whisperApiConfigured) {
        avail.effectiveBackend = QStringLiteral("whisperApi");
        avail.badgeLabel = QStringLiteral("Whisper API");
    } else if (avail.whisperCliDetected) {
        avail.effectiveBackend = QStringLiteral("whisperCli");
        avail.badgeLabel = QStringLiteral("Whisper CLI");
    } else if (avail.whisperApiConfigured) {
        avail.effectiveBackend = QStringLiteral("whisperApi");
        avail.badgeLabel = QStringLiteral("Whisper API");
    } else {
        avail.effectiveBackend = QStringLiteral("acousticOnly");
        avail.badgeLabel = QStringLiteral("纯本地声学");
    }
    return avail;
}

QVector<SubtitleCue> WindowsSpeechTranscriber::importSrtFile(
    const QString &srtPath, const QVector<SubtitleCue> &existingCues, QString *errorOut) {
    QFile file(srtPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = QStringLiteral("无法读取 SRT 文件：%1").arg(file.errorString());
        return existingCues;
    }
    const QString srtText = QString::fromUtf8(file.readAll());
    const QVector<SubtitleCue> parsed = SubtitleSrt::parse(srtText);
    if (parsed.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("SRT 文件中未解析到有效字幕条");
        return existingCues;
    }
    return SpeechAnalysis::alignSubtitlesPreservingEdits(existingCues, parsed);
}

QVector<SubtitleCue> WindowsSpeechTranscriber::transcribeWithWhisperCli(
    const QString &audioPath, const QString &cliPath, const QString &modelPath,
    const QString &language, QString *errorOut, int timeoutMs) {
    const QString resolvedCli = detectWhisperCli(cliPath);
    if (resolvedCli.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("未检测到本机 whisper-cli / faster-whisper");
        return {};
    }
    if (!QFileInfo::exists(audioPath)) {
        if (errorOut) *errorOut = QStringLiteral("音频文件不存在");
        return {};
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        if (errorOut) *errorOut = QStringLiteral("无法创建临时目录");
        return {};
    }

    const QString outBase = tempDir.filePath(QStringLiteral("transcript"));
    const QString lowerCli = QFileInfo(resolvedCli).fileName().toLower();
    QStringList args;
    QString expectedSrt = outBase + QStringLiteral(".srt");
    if (lowerCli.contains(QLatin1String("whisper-cli")) || lowerCli == QLatin1String("main.exe")) {
        if (!modelPath.trimmed().isEmpty())
            args << QStringLiteral("-m") << modelPath.trimmed();
        if (!language.trimmed().isEmpty())
            args << QStringLiteral("-l") << language.trimmed();
        args << QStringLiteral("-f") << audioPath << QStringLiteral("-osrt")
             << QStringLiteral("-of") << outBase;
    } else {
        args << audioPath << QStringLiteral("--output_format") << QStringLiteral("srt")
             << QStringLiteral("--output_dir") << tempDir.path();
        if (!language.trimmed().isEmpty())
            args << QStringLiteral("--language") << language.trimmed();
        expectedSrt =
            tempDir.filePath(QFileInfo(audioPath).completeBaseName() + QStringLiteral(".srt"));
    }

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(resolvedCli, args);
    if (!proc.waitForStarted(5000)) {
        if (errorOut) *errorOut = QStringLiteral("启动本地 Whisper CLI 失败");
        return {};
    }
    if (!proc.waitForFinished(std::clamp(timeoutMs, 5000, 600000))) {
        proc.kill();
        proc.waitForFinished(3000);
        if (errorOut) *errorOut = QStringLiteral("本地 Whisper CLI 转写超时");
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("本地 Whisper CLI 执行失败 (code=%1): %2")
                            .arg(proc.exitCode())
                            .arg(QString::fromUtf8(proc.readAll()).left(240));
        }
        return {};
    }

    QFile srtFile(expectedSrt);
    if (!srtFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = QStringLiteral("未生成预期 SRT 文件");
        return {};
    }
    return SubtitleSrt::parse(QString::fromUtf8(srtFile.readAll()));
}

QVector<SubtitleCue> WindowsSpeechTranscriber::transcribeWithWhisperApi(
    const QString &audioPath, const QString &baseUrl, const QString &apiKey, const QString &model,
    const QString &language, QString *errorOut, int timeoutMs) {
    if (apiKey.trimmed().isEmpty() || baseUrl.trimmed().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("未配置 Whisper API 地址或密钥");
        return {};
    }
    QFile *audioFile = new QFile(audioPath);
    if (!audioFile->open(QIODevice::ReadOnly)) {
        delete audioFile;
        if (errorOut) *errorOut = QStringLiteral("无法打开音频文件");
        return {};
    }

    QString endpoint = baseUrl.trimmed();
    while (endpoint.endsWith(QLatin1Char('/')))
        endpoint.chop(1);
    if (!endpoint.endsWith(QLatin1String("/audio/transcriptions")))
        endpoint += QStringLiteral("/audio/transcriptions");

    auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    audioFile->setParent(multiPart);

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"file\"; filename=\"%1\"")
                           .arg(QFileInfo(audioPath).fileName()));
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    filePart.setBodyDevice(audioFile);
    multiPart->append(filePart);

    QHttpPart modelPart;
    modelPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                        QStringLiteral("form-data; name=\"model\""));
    modelPart.setBody(
        (model.trimmed().isEmpty() ? QStringLiteral("whisper-1") : model.trimmed()).toUtf8());
    multiPart->append(modelPart);

    QHttpPart formatPart;
    formatPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                         QStringLiteral("form-data; name=\"response_format\""));
    formatPart.setBody("srt");
    multiPart->append(formatPart);

    if (!language.trimmed().isEmpty()) {
        QHttpPart langPart;
        langPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QStringLiteral("form-data; name=\"language\""));
        langPart.setBody(language.trimmed().toUtf8());
        multiPart->append(langPart);
    }

    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(endpoint)};
    req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.trimmed().toUtf8());

    QNetworkReply *reply = nam.post(req, multiPart);
    multiPart->setParent(reply);

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    bool timedOut = false;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(std::clamp(timeoutMs, 3000, 120000));
    loop.exec();
    timer.stop();

    const QByteArray payload = reply->readAll();
    const auto err = reply->error();
    const QString errStr = reply->errorString();
    reply->deleteLater();

    if (timedOut) {
        if (errorOut) *errorOut = QStringLiteral("Whisper API 请求超时");
        return {};
    }
    if (err != QNetworkReply::NoError) {
        if (errorOut) *errorOut = QStringLiteral("Whisper API 请求失败：%1").arg(errStr);
        return {};
    }
    return SubtitleSrt::parse(QString::fromUtf8(payload));
}

void WindowsSpeechTranscriber::transcribeWithWhisperApiAsync(
    QNetworkAccessManager *nam, const QString &audioPath, const QString &baseUrl,
    const QString &apiKey, const QString &model, const QString &language,
    std::function<void(QVector<SubtitleCue>, QString)> callback, int timeoutMs) {
    auto invoke = [cb = std::move(callback)](QVector<SubtitleCue> cues, QString err) mutable {
        if (cb)
            cb(std::move(cues), std::move(err));
    };
    if (!nam) {
        invoke({}, QStringLiteral("内部网络管理器未就绪"));
        return;
    }
    if (apiKey.trimmed().isEmpty() || baseUrl.trimmed().isEmpty()) {
        invoke({}, QStringLiteral("未配置 Whisper API 地址或密钥"));
        return;
    }
    auto *audioFile = new QFile(audioPath);
    if (!audioFile->open(QIODevice::ReadOnly)) {
        delete audioFile;
        invoke({}, QStringLiteral("无法打开音频文件"));
        return;
    }

    QString endpoint = baseUrl.trimmed();
    while (endpoint.endsWith(QLatin1Char('/')))
        endpoint.chop(1);
    if (!endpoint.endsWith(QLatin1String("/audio/transcriptions")))
        endpoint += QStringLiteral("/audio/transcriptions");

    auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    audioFile->setParent(multiPart);

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"file\"; filename=\"%1\"")
                           .arg(QFileInfo(audioPath).fileName()));
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    filePart.setBodyDevice(audioFile);
    multiPart->append(filePart);

    QHttpPart modelPart;
    modelPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                        QStringLiteral("form-data; name=\"model\""));
    modelPart.setBody(
        (model.trimmed().isEmpty() ? QStringLiteral("whisper-1") : model.trimmed()).toUtf8());
    multiPart->append(modelPart);

    QHttpPart formatPart;
    formatPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                         QStringLiteral("form-data; name=\"response_format\""));
    formatPart.setBody("srt");
    multiPart->append(formatPart);

    if (!language.trimmed().isEmpty()) {
        QHttpPart langPart;
        langPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QStringLiteral("form-data; name=\"language\""));
        langPart.setBody(language.trimmed().toUtf8());
        multiPart->append(langPart);
    }

    QNetworkRequest req{QUrl(endpoint)};
    req.setRawHeader("Authorization", QByteArray("Bearer ") + apiKey.trimmed().toUtf8());

    QNetworkReply *reply = nam->post(req, multiPart);
    multiPart->setParent(reply);

    auto *timer = new QTimer(reply);
    timer->setSingleShot(true);
    struct State {
        bool completed = false;
        bool timedOut = false;
        std::function<void(QVector<SubtitleCue>, QString)> cb;
    };
    auto state = std::make_shared<State>();
    state->cb = std::move(invoke);
    QPointer<QNetworkReply> weakReply(reply);

    QObject::connect(timer, &QTimer::timeout, reply, [weakReply, state] {
        if (state->completed)
            return;
        state->timedOut = true;
        if (weakReply)
            weakReply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, reply, [weakReply, timer, state] {
        timer->stop();
        if (state->completed)
            return;
        state->completed = true;
        QByteArray payload;
        QNetworkReply::NetworkError err = QNetworkReply::UnknownNetworkError;
        QString errStr;
        if (weakReply) {
            payload = weakReply->readAll();
            err = weakReply->error();
            errStr = weakReply->errorString();
            weakReply->deleteLater();
        }
        auto cb = std::move(state->cb);
        if (!cb)
            return;
        if (state->timedOut) {
            cb({}, QStringLiteral("Whisper API 请求超时"));
            return;
        }
        if (err != QNetworkReply::NoError) {
            cb({}, QStringLiteral("Whisper API 请求失败：%1").arg(errStr));
            return;
        }
        cb(SubtitleSrt::parse(QString::fromUtf8(payload)), {});
    });
    timer->start(std::clamp(timeoutMs, 3000, 120000));
}

} // namespace dogsc
