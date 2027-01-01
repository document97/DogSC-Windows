// Localhost-only HTTP JSON bridge implementation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorAgentBridge.h"
#include "AgentMediaDownloader.h"
#include "AppShell.h"
#include "EditorExportController.h"
#include "EditorLibraryController.h"
#include "EditorWindowController.h"
#include "RecorderModel.h"
#include "WindowsSpeechTranscriber.h"
#include "core/MediaRotation.h"
#include "core/ProjectEditing.h"
#include "core/SoundSynth.h"
#include "core/SpeechAnalysis.h"
#include "core/SubtitleSrt.h"
#include "editor/ProjectCommand.h"
#include "render/WebView2HtmlRenderer.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include "storage/ProjectMediaExchange.h"
#include "storage/ProjectStore.h"
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <functional>

namespace dogsc {
namespace {

AnimationTemplate animationTemplateFromId(const QString &id) {
    if (id == QLatin1String("headline")) return AnimationTemplate::headline;
    if (id == QLatin1String("calloutBadge") || id == QLatin1String("badge"))
        return AnimationTemplate::calloutBadge;
    if (id == QLatin1String("stepCounter") || id == QLatin1String("step"))
        return AnimationTemplate::stepCounter;
    if (id == QLatin1String("quoteCard") || id == QLatin1String("quote"))
        return AnimationTemplate::quoteCard;
    if (id == QLatin1String("customHtml") || id == QLatin1String("html"))
        return AnimationTemplate::customHtml;
    return AnimationTemplate::lowerThird;
}

QString animationTemplateToId(AnimationTemplate t) {
    switch (t) {
    case AnimationTemplate::headline: return QStringLiteral("headline");
    case AnimationTemplate::calloutBadge: return QStringLiteral("calloutBadge");
    case AnimationTemplate::stepCounter: return QStringLiteral("stepCounter");
    case AnimationTemplate::quoteCard: return QStringLiteral("quoteCard");
    case AnimationTemplate::customHtml: return QStringLiteral("customHtml");
    case AnimationTemplate::lowerThird: return QStringLiteral("lowerThird");
    }
    return QStringLiteral("lowerThird");
}

QString cleanSubtitleLine(const QString &text) {
    static const QRegularExpression kMultiSpace(QStringLiteral("\\s+"));
    static const QRegularExpression kTrailingPunct(QStringLiteral("[，,。！？!?；;：:]+$"));
    QStringList lines = text.split(QLatin1Char('\n'));
    QStringList cleaned;
    for (QString line : lines) {
        line = line.trimmed();
        line.replace(kMultiSpace, QStringLiteral(" "));
        line.remove(kTrailingPunct);
        line = line.trimmed();
        if (!line.isEmpty())
            cleaned.push_back(line);
    }
    return cleaned.join(QLatin1Char('\n'));
}

QString resolveSegmentId(const RecorderProject &proj, const QJsonObject &action,
                         double fullSourceDuration) {
    const QString explicitId = action.value(QStringLiteral("segmentId")).toString().trimmed();
    if (!explicitId.isEmpty())
        return explicitId;
    const int idx = action.value(QStringLiteral("index")).toInt(0);
    if (proj.timeline.sourceSequence.segments && !proj.timeline.sourceSequence.segments->isEmpty()) {
        const auto &segs = *proj.timeline.sourceSequence.segments;
        if (idx >= 0 && idx < segs.size())
            return segs[idx].id;
        return segs.first().id;
    }
    if (fullSourceDuration > 0.0)
        return QStringLiteral("00000000-0000-4000-8000-000000000001");
    return {};
}

void appendInkRange(QVariantList &inkRanges, double startTime, double endTime,
                    const QString &track, const QString &kind, const QString &label) {
    const double s = std::max(0.0, startTime);
    const double e = std::max(s + 0.12, endTime);
    inkRanges.append(QVariantMap{
        {QStringLiteral("startTime"), s},
        {QStringLiteral("endTime"), e},
        {QStringLiteral("track"), track},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("label"), label},
    });
}

bool resolveSpeechAnchorTiming(const QVector<SubtitleCue> &cues, const QJsonValue &anchorVal,
                               double &outStart, double &outDuration) {
    if (anchorVal.isNull() || anchorVal.isUndefined() || cues.isEmpty())
        return false;
    QString cueId;
    QString phrase;
    double leadIn = 0.0;
    double tailOut = 0.0;
    if (anchorVal.isString()) {
        const QString s = anchorVal.toString().trimmed();
        cueId = s;
        phrase = s;
    } else if (anchorVal.isObject()) {
        const QJsonObject obj = anchorVal.toObject();
        cueId = obj.value(QStringLiteral("cueId")).toString().trimmed();
        if (cueId.isEmpty())
            cueId = obj.value(QStringLiteral("subtitleCueId")).toString().trimmed();
        phrase = obj.value(QStringLiteral("phrase")).toString().trimmed();
        if (phrase.isEmpty())
            phrase = obj.value(QStringLiteral("text")).toString().trimmed();
        leadIn = std::clamp(obj.value(QStringLiteral("leadIn")).toDouble(0.0), 0.0, 2.0);
        tailOut = std::clamp(obj.value(QStringLiteral("tailOut")).toDouble(0.0), 0.0, 4.0);
    }
    const SubtitleCue *matched = nullptr;
    if (!cueId.isEmpty()) {
        for (const auto &c : cues) {
            if (c.id.compare(cueId, Qt::CaseInsensitive) == 0) {
                matched = &c;
                break;
            }
        }
    }
    if (!matched && !phrase.isEmpty()) {
        for (const auto &c : cues) {
            if (c.text.contains(phrase, Qt::CaseInsensitive)) {
                matched = &c;
                break;
            }
        }
    }
    if (!matched)
        return false;
    outStart = std::max(0.0, matched->timing.startTime - leadIn);
    outDuration = std::max(0.4, matched->timing.duration + leadIn + tailOut);
    return true;
}

ProjectMediaAsset::Kind inferMediaAssetKind(const QString &filePath) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == QLatin1String("png") || ext == QLatin1String("jpg") || ext == QLatin1String("jpeg") ||
        ext == QLatin1String("webp") || ext == QLatin1String("gif") || ext == QLatin1String("svg") ||
        ext == QLatin1String("bmp"))
        return ProjectMediaAsset::Kind::image;
    if (ext == QLatin1String("wav") || ext == QLatin1String("mp3") || ext == QLatin1String("m4a") ||
        ext == QLatin1String("aac") || ext == QLatin1String("ogg") || ext == QLatin1String("flac"))
        return ProjectMediaAsset::Kind::audio;
    return ProjectMediaAsset::Kind::video;
}

QString mediaKindToString(ProjectMediaAsset::Kind kind) {
    switch (kind) {
    case ProjectMediaAsset::Kind::image: return QStringLiteral("image");
    case ProjectMediaAsset::Kind::audio: return QStringLiteral("audio");
    case ProjectMediaAsset::Kind::video: return QStringLiteral("video");
    }
    return QStringLiteral("video");
}

} // namespace

QStringList EditorAgentBridge::allowedTemplateNames() {
    return {
        QStringLiteral("DogSC-Guide.md"),
        QStringLiteral("DogSC-Skill.md"),
        QStringLiteral("DogSCMotion.js"),
        QStringLiteral("Skill-MotionPackaging.md"),
        QStringLiteral("Skill-SpeechCut.md"),
        QStringLiteral("Skill-Subtitles.md"),
    };
}

QString EditorAgentBridge::resolveAgentTemplatePath(const QString &fileName) {
    const QString trimmed = fileName.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(QLatin1Char('/')) ||
        trimmed.contains(QLatin1Char('\\')) || trimmed.contains(QStringLiteral(".."))) {
        return {};
    }
    if (!allowedTemplateNames().contains(trimmed))
        return {};
    const QStringList roots = {
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("resources/agent")),
#ifdef DOGSC_SOURCE_DIR
        QDir(QStringLiteral(DOGSC_SOURCE_DIR)).filePath(QStringLiteral("resources/agent")),
#endif
        QDir::current().filePath(QStringLiteral("resources/agent")),
    };
    for (const QString &root : roots) {
        const QString candidate = QDir(root).filePath(trimmed);
        if (QFileInfo::exists(candidate) && QFileInfo(candidate).isFile())
            return candidate;
    }
    return {};
}

EditorAgentBridge::EditorAgentBridge(EditorWindowController *owner, QObject *parent)
    : QObject(parent), m_owner(owner),
      m_token(QUuid::createUuid().toString(QUuid::Id128).toLower()) {}

EditorAgentBridge::~EditorAgentBridge() {
    stop();
}

void EditorAgentBridge::setApplicationServices(AppShell *appShell, RecorderModel *recorder,
                                               std::function<void()> activateAppCallback) {
    m_appShell = appShell;
    m_recorder = recorder;
    m_activateAppCallback = std::move(activateAppCallback);
}

void EditorAgentBridge::bind(EditorStore *store, EditorMediaSession *media,
                             EditorPlaybackController *playback,
                             EditorTimelineController *timeline, const QString &packagePath) {
    ++m_bindGeneration;
    m_store = store;
    m_media = media;
    m_playback = playback;
    m_timeline = timeline;
    m_packagePath = packagePath;
    if (isRunning())
        writeDiscoveryFile();
    emit stateChanged();
}

void EditorAgentBridge::unbind() {
    ++m_bindGeneration;
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    if (isRunning())
        writeDiscoveryFile();
    emit stateChanged();
}

QString EditorAgentBridge::discoveryFilePath() const {
    if (!m_discoveryOverride.isEmpty())
        return m_discoveryOverride;
    const QString home = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return QDir(home).filePath(QStringLiteral(".dogsc/bridge.json"));
}

bool EditorAgentBridge::start(quint16 preferredPort) {
    if (isRunning())
        return true;
    m_server = std::make_unique<QTcpServer>(this);
    connect(m_server.get(), &QTcpServer::newConnection, this,
            &EditorAgentBridge::handleIncomingConnection);
    if (!m_server->listen(QHostAddress::LocalHost, preferredPort)) {
        m_server.reset();
        emit stateChanged();
        return false;
    }
    writeDiscoveryFile();
    emit stateChanged();
    return true;
}

void EditorAgentBridge::stop() {
    if (m_server) {
        m_server->close();
        m_server.reset();
    }
    removeDiscoveryFile();
    emit stateChanged();
}

void EditorAgentBridge::writeDiscoveryFile() {
    if (!isRunning())
        return;
    const QString path = discoveryFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject doc{
        {QStringLiteral("port"), port()},
        {QStringLiteral("url"), endpointUrl()},
        {QStringLiteral("endpoint"), endpointUrl()},
        {QStringLiteral("token"), m_token},
        {QStringLiteral("pid"), qint64(QCoreApplication::applicationPid())},
        {QStringLiteral("version"), QStringLiteral(DOGSC_VERSION)},
        {QStringLiteral("projectTitle"), m_store ? m_store->project().title : QString{}},
        {QStringLiteral("packagePath"), m_packagePath},
    };
    const QByteArray payload = QJsonDocument(doc).toJson(QJsonDocument::Indented);
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly) && f.write(payload) == payload.size())
        f.commit();
    else
        f.cancelWriting();
}

void EditorAgentBridge::removeDiscoveryFile() {
    const QString path = discoveryFilePath();
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const auto parsed = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    if (parsed.value(QStringLiteral("token")).toString() == m_token &&
        parsed.value(QStringLiteral("pid")).toInteger() ==
            qint64(QCoreApplication::applicationPid())) {
        QFile::remove(path);
    }
}

void EditorAgentBridge::handleIncomingConnection() {
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        QPointer<EditorAgentBridge> weakBridge(this);
        QPointer<QTcpSocket> weakSocket(socket);
        auto buffer = std::make_shared<QByteArray>();
        auto *idleTimer = new QTimer(socket);
        idleTimer->setSingleShot(true);
        connect(idleTimer, &QTimer::timeout, socket, [weakSocket]() {
            if (weakSocket)
                weakSocket->abort();
        });
        idleTimer->start(30000);

        connect(socket, &QTcpSocket::readyRead, this, [weakBridge, weakSocket, buffer, idleTimer]() {
            if (!weakBridge || !weakSocket)
                return;
            constexpr qsizetype kMaxRequestBytes = 16 * 1024 * 1024;
            constexpr qsizetype kMaxHeaderBytes = 64 * 1024;
            buffer->append(weakSocket->readAll());
            const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                if (buffer->size() > kMaxHeaderBytes) {
                    idleTimer->stop();
                    buffer->clear();
                    weakBridge->writeJsonResponse(
                        weakSocket, 431, QStringLiteral("Request Header Fields Too Large"),
                        {{QStringLiteral("error"), QStringLiteral("HTTP 请求头过大")}});
                }
                return;
            }
            const QByteArray headerPart = buffer->left(headerEnd);
            qsizetype contentLength = 0;
            for (const QByteArray &line : headerPart.split('\n')) {
                const QByteArray trimmed = line.trimmed();
                if (trimmed.toLower().startsWith("content-length:")) {
                    bool okLen = false;
                    const qint64 parsed = trimmed.mid(15).trimmed().toLongLong(&okLen);
                    if (!okLen || parsed < 0) {
                        idleTimer->stop();
                        buffer->clear();
                        weakBridge->writeJsonResponse(
                            weakSocket, 400, QStringLiteral("Bad Request"),
                            {{QStringLiteral("error"), QStringLiteral("无效的 Content-Length")}});
                        return;
                    }
                    if (parsed > kMaxRequestBytes) {
                        idleTimer->stop();
                        buffer->clear();
                        weakBridge->writeJsonResponse(
                            weakSocket, 413, QStringLiteral("Payload Too Large"),
                            {{QStringLiteral("error"), QStringLiteral("请求体超过 16 MiB 限制")}});
                        return;
                    }
                    contentLength = qsizetype(parsed);
                }
            }
            if (buffer->size() > headerEnd + 4 + kMaxRequestBytes) {
                idleTimer->stop();
                buffer->clear();
                weakBridge->writeJsonResponse(
                    weakSocket, 413, QStringLiteral("Payload Too Large"),
                    {{QStringLiteral("error"), QStringLiteral("请求体超过 16 MiB 限制")}});
                return;
            }
            if (buffer->size() < headerEnd + 4 + contentLength)
                return;
            idleTimer->stop();
            const QByteArray fullReq = *buffer;
            buffer->clear();
            weakBridge->processHttpRequest(weakSocket, fullReq);
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void EditorAgentBridge::writeJsonResponse(QTcpSocket *socket, int statusCode,
                                          const QString &statusText, const QJsonObject &body) {
    if (!socket || socket->state() == QAbstractSocket::UnconnectedState)
        return;
    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    const QByteArray resp =
        QStringLiteral("HTTP/1.1 %1 %2\r\n"
                       "Content-Type: application/json; charset=utf-8\r\n"
                       "Content-Length: %3\r\n"
                       "Connection: close\r\n\r\n")
            .arg(statusCode)
            .arg(statusText)
            .arg(payload.size())
            .toUtf8() +
        payload;
    socket->write(resp);
    socket->flush();
    socket->disconnectFromHost();
}

void EditorAgentBridge::processHttpRequest(QTcpSocket *socket, const QByteArray &raw) {
    const qsizetype headerEnd = raw.indexOf("\r\n\r\n");
    if (headerEnd < 0) {
        writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                          {{QStringLiteral("error"), QStringLiteral("Malformed HTTP request")}});
        return;
    }
    const QList<QByteArray> lines = raw.left(headerEnd).split('\n');
    if (lines.isEmpty()) {
        writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                          {{QStringLiteral("error"), QStringLiteral("Empty request line")}});
        return;
    }
    const QList<QByteArray> parts = lines.first().trimmed().split(' ');
    if (parts.size() < 2) {
        writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                          {{QStringLiteral("error"), QStringLiteral("Invalid request line")}});
        return;
    }
    const QString method = QString::fromLatin1(parts[0]).toUpper();
    const QString path = QString::fromUtf8(parts[1]).section(QLatin1Char('?'), 0, 0);

    if (method == QLatin1String("GET") && path == QLatin1String("/health")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"),
                          {{QStringLiteral("ok"), true},
                           {QStringLiteral("version"), QStringLiteral(DOGSC_VERSION)},
                           {QStringLiteral("hasProject"), m_store != nullptr}});
        return;
    }

    QString authHeader;
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QByteArray l = lines[i].trimmed();
        if (l.toLower().startsWith("authorization:")) {
            authHeader = QString::fromUtf8(l.mid(14).trimmed());
            break;
        }
    }
    if (authHeader != QStringLiteral("Bearer ") + m_token) {
        writeJsonResponse(socket, 401, QStringLiteral("Unauthorized"),
                          {{QStringLiteral("error"), QStringLiteral("Invalid or missing bearer token")}});
        return;
    }

    const auto parseOptionalJsonBody = [&]() -> QJsonObject {
        const QByteArray bodyBytes = raw.mid(headerEnd + 4).trimmed();
        if (bodyBytes.isEmpty())
            return {};
        const QJsonDocument doc = QJsonDocument::fromJson(bodyBytes);
        return doc.isObject() ? doc.object() : QJsonObject{};
    };

    // --- Application-level routes (available even when no project is open) ---
    if (method == QLatin1String("GET") && path == QLatin1String("/app/status")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), appStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/app/activate")) {
        if (m_activateAppCallback)
            m_activateAppCallback();
        else if (m_owner)
            m_owner->presentEditor();
        writeJsonResponse(socket, 200, QStringLiteral("OK"), appStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/projects/list")) {
        if (m_appShell)
            m_appShell->refreshProjectCatalog();
        writeJsonResponse(socket, 200, QStringLiteral("OK"), projectListJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/projects/open")) {
        const QJsonObject obj = parseOptionalJsonBody();
        QString targetPath = obj.value(QStringLiteral("path")).toString().trimmed();
        if (targetPath.isEmpty())
            targetPath = obj.value(QStringLiteral("packagePath")).toString().trimmed();
        if (targetPath.isEmpty() || !QFileInfo::exists(targetPath)) {
            writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("项目路径不存在或为空")}});
            return;
        }
        if (!m_owner) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("编辑器控制器不可用")}});
            return;
        }
        QPointer<EditorWindowController> weakOwner(m_owner);
        m_owner->closeForReplacement([weakOwner, targetPath](bool ok) {
            if (ok && weakOwner) {
                weakOwner->presentEditor();
                weakOwner->openProject(targetPath);
            }
        });
        writeJsonResponse(socket, 200, QStringLiteral("OK"),
                          {{QStringLiteral("ok"), true},
                           {QStringLiteral("path"), targetPath},
                           {QStringLiteral("opening"), true}});
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/projects/create")) {
        const QJsonObject obj = parseOptionalJsonBody();
        if (!m_owner) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("编辑器控制器不可用")}});
            return;
        }
        const QString videoPath = obj.value(QStringLiteral("videoPath")).toString().trimmed();
        if (!videoPath.isEmpty()) {
            if (!QFileInfo::exists(videoPath)) {
                writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                                  {{QStringLiteral("ok"), false},
                                   {QStringLiteral("error"), QStringLiteral("指定的视频文件不存在")}});
                return;
            }
            m_owner->presentEditor();
            m_owner->importVideoFile(videoPath);
            writeJsonResponse(socket, 200, QStringLiteral("OK"),
                              {{QStringLiteral("ok"), true},
                               {QStringLiteral("mode"), QStringLiteral("import_video")},
                               {QStringLiteral("videoPath"), videoPath}});
            return;
        }
        const QString title = obj.value(QStringLiteral("title")).toString().trimmed();
        QString projectsDir = m_owner->resolvedProjectsFolderPath();
        if (projectsDir.isEmpty() && m_appShell && m_appShell->preferences())
            projectsDir = m_appShell->preferences()->savedProjectsFolder();
        if (projectsDir.isEmpty())
            projectsDir = QDir::temp().filePath(QStringLiteral("DogSCProjects"));
        QDir().mkpath(projectsDir);
        try {
            const RecordingSession session = ProjectStore::createSession(
                projectsDir, title.isEmpty() ? QStringLiteral("未命名项目") : title);
            RecorderProject proj;
            proj.title = title.isEmpty() ? QStringLiteral("未命名项目") : title;
            ProjectStore::saveProject(proj, session);
            const QString pkgPath = session.packagePath;
            QPointer<EditorWindowController> weakOwner(m_owner);
            m_owner->closeForReplacement([weakOwner, pkgPath](bool ok) {
                if (ok && weakOwner) {
                    weakOwner->presentEditor();
                    weakOwner->openProject(pkgPath);
                }
            });
            writeJsonResponse(socket, 200, QStringLiteral("OK"),
                              {{QStringLiteral("ok"), true},
                               {QStringLiteral("mode"), QStringLiteral("empty")},
                               {QStringLiteral("title"), proj.title},
                               {QStringLiteral("packagePath"), pkgPath}});
        } catch (const std::exception &e) {
            writeJsonResponse(socket, 500, QStringLiteral("Internal Server Error"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QString::fromUtf8(e.what())}});
        }
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/recording/status")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), recordingStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/recording/prepare")) {
        if (!m_recorder) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("录制控制器不可用")}});
            return;
        }
        const QJsonObject obj = parseOptionalJsonBody();
        if (obj.contains(QStringLiteral("source"))) {
            const QString src = obj.value(QStringLiteral("source")).toString().trimmed();
            if (!src.isEmpty())
                m_recorder->selectCaptureSource(src);
        }
        if (obj.contains(QStringLiteral("displayId")) && m_recorder->selector()) {
            const quint32 did = quint32(obj.value(QStringLiteral("displayId")).toInteger(0));
            if (did != 0)
                m_recorder->selector()->chooseDisplay(did);
        }
        if (obj.contains(QStringLiteral("windowId")) && m_recorder->selector()) {
            const quint32 wid = quint32(obj.value(QStringLiteral("windowId")).toInteger(0));
            if (wid != 0)
                m_recorder->selector()->chooseWindow(wid);
        }
        if (obj.contains(QStringLiteral("title")))
            m_recorder->setTitleDraft(obj.value(QStringLiteral("title")).toString());
        if (obj.contains(QStringLiteral("countdownEnabled")))
            m_recorder->setCountdownEnabled(obj.value(QStringLiteral("countdownEnabled")).toBool());
        if (obj.contains(QStringLiteral("microphoneId")))
            m_recorder->selectMicrophone(obj.value(QStringLiteral("microphoneId")).toString());
        if (obj.contains(QStringLiteral("cameraId")))
            m_recorder->selectCamera(obj.value(QStringLiteral("cameraId")).toString());
        if (obj.contains(QStringLiteral("systemAudio")))
            m_recorder->setDefaultSystemAudioRecordingEnabled(
                obj.value(QStringLiteral("systemAudio")).toBool());
        if (obj.contains(QStringLiteral("fps")))
            m_recorder->setCaptureFrameRate(obj.value(QStringLiteral("fps")).toInt(60));
        m_recorder->refreshCaptureReadiness();
        writeJsonResponse(socket, 200, QStringLiteral("OK"), recordingStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/recording/start")) {
        if (!m_recorder) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("录制控制器不可用")}});
            return;
        }
        if (!m_recorder->canStartRecording()) {
            QJsonObject errObj = recordingStatusJson();
            errObj.insert(QStringLiteral("ok"), false);
            errObj.insert(QStringLiteral("error"),
                          QStringLiteral("当前尚未就绪，无法开始录制：%1")
                              .arg(m_recorder->startAvailabilityName()));
            writeJsonResponse(socket, 409, QStringLiteral("Conflict"), errObj);
            return;
        }
        m_recorder->startRecording();
        writeJsonResponse(socket, 200, QStringLiteral("OK"), recordingStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/recording/control")) {
        if (!m_recorder) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("录制控制器不可用")}});
            return;
        }
        const QJsonObject obj = parseOptionalJsonBody();
        const QString cmd = obj.value(QStringLiteral("command")).toString().trimmed().toLower();
        if (cmd == QLatin1String("stop")) {
            m_recorder->stopRecording();
        } else if (cmd == QLatin1String("pause")) {
            if (!m_recorder->paused())
                m_recorder->toggleRecordingPause();
        } else if (cmd == QLatin1String("resume")) {
            if (m_recorder->paused())
                m_recorder->toggleRecordingPause();
        } else if (cmd == QLatin1String("toggle_pause")) {
            m_recorder->toggleRecordingPause();
        } else if (cmd == QLatin1String("marker")) {
            m_recorder->addRecordingMarker();
        } else if (cmd == QLatin1String("cancel_countdown")) {
            m_recorder->cancelCountdown();
        } else if (cmd == QLatin1String("restart")) {
            m_recorder->restartCurrentRecording();
        } else if (cmd == QLatin1String("discard")) {
            if (m_recorder->phase() == QLatin1String("recordingComplete"))
                m_recorder->discardCompletedRecording();
            else
                m_recorder->discardCurrentRecording();
        } else if (cmd == QLatin1String("save")) {
            m_recorder->saveCompletedRecording();
        } else if (cmd == QLatin1String("edit")) {
            m_recorder->editCompletedRecording();
        } else if (cmd == QLatin1String("rename")) {
            const QString newTitle = obj.value(QStringLiteral("title")).toString().trimmed();
            if (!m_recorder->renameCompletedRecording(newTitle)) {
                writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                                  {{QStringLiteral("ok"), false},
                                   {QStringLiteral("error"), QStringLiteral("重命名失败或当前无已完成录制")}});
                return;
            }
        } else {
            writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("未知录制控制命令：%1").arg(cmd)}});
            return;
        }
        writeJsonResponse(socket, 200, QStringLiteral("OK"), recordingStatusJson());
        return;
    }

    if (!m_store) {
        writeJsonResponse(socket, 409, QStringLiteral("Conflict"),
                          {{QStringLiteral("error"), QStringLiteral("No project is currently open")}});
        return;
    }

    // --- Editor-level export routes ---
    if (method == QLatin1String("POST") &&
        (path == QLatin1String("/export/video") || path == QLatin1String("/export/audio"))) {
        EditorExportController *exp = m_owner ? m_owner->exporter() : nullptr;
        if (!exp) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("导出控制器不可用")}});
            return;
        }
        if (exp->isExporting()) {
            QJsonObject busy = exportStatusJson();
            busy.insert(QStringLiteral("ok"), false);
            busy.insert(QStringLiteral("error"), QStringLiteral("当前已有正在进行的导出任务"));
            writeJsonResponse(socket, 409, QStringLiteral("Conflict"), busy);
            return;
        }
        const QJsonObject obj = parseOptionalJsonBody();
        const bool isAudio = (path == QLatin1String("/export/audio"));
        exp->setOutputKind(isAudio ? QStringLiteral("audio") : QStringLiteral("video"));
        if (!isAudio) {
            if (obj.contains(QStringLiteral("resolution")))
                exp->setResolution(obj.value(QStringLiteral("resolution")).toString());
            if (obj.contains(QStringLiteral("frameRate")))
                exp->setFrameRate(obj.value(QStringLiteral("frameRate")).toInt(60));
            if (obj.contains(QStringLiteral("videoCodec")))
                exp->setVideoCodec(obj.value(QStringLiteral("videoCodec")).toString());
            if (obj.contains(QStringLiteral("quality")))
                exp->setQuality(obj.value(QStringLiteral("quality")).toString());
        }
        if (obj.contains(QStringLiteral("outputDirectory"))) {
            const QString outDir = obj.value(QStringLiteral("outputDirectory")).toString().trimmed();
            if (!outDir.isEmpty())
                exp->setOutputDirectory(outDir);
        }
        if (obj.contains(QStringLiteral("outputBaseName"))) {
            const QString base = obj.value(QStringLiteral("outputBaseName")).toString().trimmed();
            if (!base.isEmpty() && !exp->setOutputBaseName(base)) {
                writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                                  {{QStringLiteral("ok"), false},
                                   {QStringLiteral("error"), exp->outputNameError()}});
                return;
            }
        }
        if (!exp->canStartExport()) {
            writeJsonResponse(socket, 409, QStringLiteral("Conflict"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), exp->disabledExportReason()}});
            return;
        }
        m_activeExportId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(12).toLower();
        exp->startExport();
        writeJsonResponse(socket, 200, QStringLiteral("OK"), exportStatusJson());
        return;
    }
    if ((method == QLatin1String("GET") || method == QLatin1String("POST")) &&
        path == QLatin1String("/export/status")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), exportStatusJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/export/cancel")) {
        EditorExportController *exp = m_owner ? m_owner->exporter() : nullptr;
        if (!exp) {
            writeJsonResponse(socket, 503, QStringLiteral("Service Unavailable"),
                              {{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("导出控制器不可用")}});
            return;
        }
        exp->cancelExport();
        QJsonObject res = exportStatusJson();
        res.insert(QStringLiteral("cancelled"), true);
        writeJsonResponse(socket, 200, QStringLiteral("OK"), res);
        return;
    }

    if (method == QLatin1String("GET") && path == QLatin1String("/project")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), projectSummaryJson());
        return;
    }
    if (method == QLatin1String("GET") && path == QLatin1String("/timeline")) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), timelineSnapshotJson());
        return;
    }
    if ((method == QLatin1String("GET") && path == QLatin1String("/audio/pause-groups")) ||
        (method == QLatin1String("POST") && path == QLatin1String("/audio/analyze-edits"))) {
        writeJsonResponse(socket, 200, QStringLiteral("OK"), analyzePauseGroupsJson());
        return;
    }
    if (method == QLatin1String("POST") && path == QLatin1String("/actions")) {
        if (m_store->hasInteraction()) {
            writeJsonResponse(
                socket, 409, QStringLiteral("Conflict"),
                {{QStringLiteral("ok"), false},
                 {QStringLiteral("error"),
                  QStringLiteral("编辑器正在进行交互操作，请等待完成后重新读取时间线")}});
            return;
        }
        const QByteArray bodyBytes = raw.mid(headerEnd + 4);
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(bodyBytes, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            writeJsonResponse(socket, 400, QStringLiteral("Bad Request"),
                              {{QStringLiteral("error"), QStringLiteral("Invalid JSON body")}});
            return;
        }
        const QJsonObject obj = doc.object();
        if (obj.contains(QStringLiteral("revision"))) {
            const qint64 supplied = obj.value(QStringLiteral("revision")).toInteger(-1);
            if (supplied < 0 || quint64(supplied) != m_store->revision()) {
                writeJsonResponse(
                    socket, 409, QStringLiteral("Conflict"),
                    {{QStringLiteral("ok"), false},
                     {QStringLiteral("revision"), qint64(m_store->revision())},
                     {QStringLiteral("error"),
                      QStringLiteral("工程版本已过期，未执行任何修改，请重新读取时间线")}});
                return;
            }
        }
        QJsonArray actions;
        if (obj.contains(QStringLiteral("actions")) && obj.value(QStringLiteral("actions")).isArray())
            actions = obj.value(QStringLiteral("actions")).toArray();
        else if (obj.contains(QStringLiteral("type")))
            actions.append(obj);
        const QString label = obj.value(QStringLiteral("undoLabel")).toString(QStringLiteral("AI 编辑"));

        bool hasAsyncDownload = false;
        for (const QJsonValue &v : actions) {
            const QString t = v.toObject().value(QStringLiteral("type")).toString();
            if (t == QLatin1String("image_download") || t == QLatin1String("sound_download")) {
                hasAsyncDownload = true;
                break;
            }
        }
        if (hasAsyncDownload) {
            struct AsyncBatchState {
                QJsonArray actions;
                QString label;
                quint64 expectedGen = 0;
                QString expectedPkg;
                QStringList downloadedPaths;
            };
            auto batch = std::make_shared<AsyncBatchState>();
            batch->actions = actions;
            batch->label = label;
            batch->expectedGen = m_bindGeneration;
            batch->expectedPkg = m_packagePath;

            QPointer<EditorAgentBridge> weakBridge(this);
            QPointer<QTcpSocket> weakSocket(socket);

            auto stepFn = std::make_shared<std::function<void(int)>>();
            *stepFn = [weakBridge, weakSocket, batch, stepFn](int idx) {
                auto cleanupDownloads = [&]() {
                    for (const QString &p : batch->downloadedPaths)
                        if (!p.isEmpty())
                            QFile::remove(p);
                    batch->downloadedPaths.clear();
                };
                if (!weakBridge || weakBridge->m_bindGeneration != batch->expectedGen ||
                    !weakBridge->m_store || weakBridge->m_packagePath != batch->expectedPkg) {
                    cleanupDownloads();
                    if (weakBridge && weakSocket) {
                        weakBridge->writeJsonResponse(
                            weakSocket, 409, QStringLiteral("Conflict"),
                            {{QStringLiteral("ok"), false},
                             {QStringLiteral("error"),
                              QStringLiteral("工程已切换或关闭，下载操作已取消")}});
                    } else if (weakSocket) {
                        weakSocket->abort();
                    }
                    return;
                }
                while (idx < batch->actions.size()) {
                    QJsonObject act = batch->actions[idx].toObject();
                    const QString t = act.value(QStringLiteral("type")).toString();
                    if (t == QLatin1String("image_download") || t == QLatin1String("sound_download")) {
                        const QString url = act.value(QStringLiteral("url")).toString().trimmed();
                        const QString prefName = act.value(QStringLiteral("name")).toString().trimmed();
                        const auto kind = (t == QLatin1String("image_download"))
                                              ? AgentMediaDownloader::MediaKind::image
                                              : AgentMediaDownloader::MediaKind::audio;
                        AgentMediaDownloader::downloadToPackageAsync(
                            &weakBridge->m_nam, url, batch->expectedPkg, kind, prefName,
                            AgentMediaDownloader::kDefaultTimeoutMs,
                            [weakBridge, weakSocket, batch, stepFn, idx,
                             act](AgentMediaDownloader::DownloadResult res) mutable {
                                if (res.ok && !res.localPath.isEmpty())
                                    batch->downloadedPaths.push_back(res.localPath);
                                if (!weakBridge ||
                                    weakBridge->m_bindGeneration != batch->expectedGen ||
                                    !weakBridge->m_store ||
                                    weakBridge->m_packagePath != batch->expectedPkg) {
                                    for (const QString &p : batch->downloadedPaths)
                                        if (!p.isEmpty())
                                            QFile::remove(p);
                                    batch->downloadedPaths.clear();
                                    if (weakBridge && weakSocket) {
                                        weakBridge->writeJsonResponse(
                                            weakSocket, 409, QStringLiteral("Conflict"),
                                            {{QStringLiteral("ok"), false},
                                             {QStringLiteral("error"),
                                              QStringLiteral("工程已切换或关闭，下载操作已取消")}});
                                    } else if (weakSocket) {
                                        weakSocket->abort();
                                    }
                                    return;
                                }
                                act.insert(QStringLiteral("_preDownloaded"), true);
                                act.insert(QStringLiteral("_preDownloadedOk"), res.ok);
                                act.insert(QStringLiteral("_preDownloadedLocalPath"), res.localPath);
                                act.insert(QStringLiteral("_preDownloadedRelativePath"),
                                           res.relativePath);
                                act.insert(QStringLiteral("_preDownloadedError"), res.error);
                                batch->actions[idx] = act;
                                (*stepFn)(idx + 1);
                            });
                        return;
                    }
                    ++idx;
                }
                const QJsonObject result = weakBridge->executeActions(batch->actions, batch->label);
                if (weakSocket) {
                    weakBridge->writeJsonResponse(
                        weakSocket, result.value(QStringLiteral("ok")).toBool() ? 200 : 400,
                        result.value(QStringLiteral("ok")).toBool() ? QStringLiteral("OK")
                                                                    : QStringLiteral("Bad Request"),
                        result);
                }
            };
            (*stepFn)(0);
            return;
        }

        const QJsonObject result = executeActions(actions, label);
        writeJsonResponse(socket, result.value(QStringLiteral("ok")).toBool() ? 200 : 400,
                          result.value(QStringLiteral("ok")).toBool() ? QStringLiteral("OK")
                                                                      : QStringLiteral("Bad Request"),
                          result);
        return;
    }

    writeJsonResponse(socket, 404, QStringLiteral("Not Found"),
                      {{QStringLiteral("error"), QStringLiteral("Unknown route: %1 %2").arg(method, path)}});
}

QJsonObject EditorAgentBridge::appStatusJson() const {
    const EditorExportController *exp = m_owner ? m_owner->exporter() : nullptr;
    QJsonObject res{
        {QStringLiteral("ok"), true},
        {QStringLiteral("running"), true},
        {QStringLiteral("version"), QStringLiteral(DOGSC_VERSION)},
        {QStringLiteral("pid"), qint64(QCoreApplication::applicationPid())},
        {QStringLiteral("port"), port()},
        {QStringLiteral("endpoint"), endpointUrl()},
        {QStringLiteral("hasProject"), m_store != nullptr},
        {QStringLiteral("projectTitle"), m_store ? m_store->project().title : QString{}},
        {QStringLiteral("packagePath"), m_packagePath},
        {QStringLiteral("editorPhase"), m_owner ? m_owner->phase() : QString{}},
        {QStringLiteral("recorderPhase"), m_recorder ? m_recorder->phase() : QString{}},
        {QStringLiteral("isExporting"), exp ? exp->isExporting() : false},
        {QStringLiteral("exportProgress"), exp ? exp->exportProgress() : 0.0},
    };
    return res;
}

QJsonObject EditorAgentBridge::projectListJson() const {
    QJsonArray recentArr;
    QJsonArray recoverableArr;
    QString projectsDir;
    if (m_appShell) {
        if (m_appShell->preferences())
            projectsDir = m_appShell->preferences()->savedProjectsFolder();
        for (const auto &v : m_appShell->recentProjects())
            recentArr.append(QJsonObject::fromVariantMap(v.toMap()));
        for (const auto &v : m_appShell->recoverableProjects())
            recoverableArr.append(QJsonObject::fromVariantMap(v.toMap()));
    } else if (m_owner) {
        projectsDir = m_owner->resolvedProjectsFolderPath();
        for (const auto &v : m_owner->recentProjects())
            recentArr.append(QJsonObject::fromVariantMap(v.toMap()));
    }
    QJsonArray diskProjects;
    if (!projectsDir.isEmpty() && QDir(projectsDir).exists()) {
        const QFileInfoList entries =
            QDir(projectsDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
        for (const QFileInfo &fi : entries) {
            if (fi.fileName().endsWith(QStringLiteral(".dogsc"), Qt::CaseInsensitive) ||
                QFileInfo::exists(QDir(fi.absoluteFilePath()).filePath(QStringLiteral("project.json")))) {
                diskProjects.append(QJsonObject{
                    {QStringLiteral("name"), fi.completeBaseName()},
                    {QStringLiteral("path"), fi.absoluteFilePath()},
                    {QStringLiteral("modifiedAt"), fi.lastModified().toUTC().toString(Qt::ISODate)},
                });
            }
        }
    }
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("projectsDirectory"), projectsDir},
        {QStringLiteral("openPackagePath"), m_packagePath},
        {QStringLiteral("recentProjects"), recentArr},
        {QStringLiteral("recoverableProjects"), recoverableArr},
        {QStringLiteral("projects"), diskProjects},
    };
}

QJsonObject EditorAgentBridge::recordingStatusJson() const {
    if (!m_recorder) {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("录制控制器不可用")}};
    }
    QJsonArray displaysArr, windowsArr, camerasArr, micsArr;
    if (m_recorder->selector()) {
        for (const auto &v : m_recorder->selector()->displays())
            displaysArr.append(QJsonObject::fromVariantMap(v.toMap()));
        for (const auto &v : m_recorder->selector()->windows())
            windowsArr.append(QJsonObject::fromVariantMap(v.toMap()));
    }
    for (const auto &v : m_recorder->cameras())
        camerasArr.append(QJsonObject::fromVariantMap(v.toMap()));
    for (const auto &v : m_recorder->microphones())
        micsArr.append(QJsonObject::fromVariantMap(v.toMap()));
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("phase"), m_recorder->phase()},
        {QStringLiteral("mode"), m_recorder->mode()},
        {QStringLiteral("selectedSource"), m_recorder->selectedSource()},
        {QStringLiteral("confirmedSource"), m_recorder->confirmedSource()},
        {QStringLiteral("canStartRecording"), m_recorder->canStartRecording()},
        {QStringLiteral("startAvailability"), m_recorder->startAvailabilityName()},
        {QStringLiteral("paused"), m_recorder->paused()},
        {QStringLiteral("countingDown"), m_recorder->countingDown()},
        {QStringLiteral("countdownSeconds"), m_recorder->countdownSeconds()},
        {QStringLiteral("elapsedText"), m_recorder->elapsedText()},
        {QStringLiteral("markerCount"), m_recorder->markerCount()},
        {QStringLiteral("titleDraft"), m_recorder->titleDraft()},
        {QStringLiteral("completedTitle"), m_recorder->completedTitle()},
        {QStringLiteral("projectPath"), m_recorder->projectPath()},
        {QStringLiteral("errorMessage"), m_recorder->errorMessage()},
        {QStringLiteral("displays"), displaysArr},
        {QStringLiteral("windows"), windowsArr},
        {QStringLiteral("cameras"), camerasArr},
        {QStringLiteral("microphones"), micsArr},
    };
}

QJsonObject EditorAgentBridge::exportStatusJson() const {
    const EditorExportController *exp = m_owner ? m_owner->exporter() : nullptr;
    if (!exp) {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("导出控制器不可用")}};
    }
    QString state = QStringLiteral("idle");
    if (exp->isExporting())
        state = QStringLiteral("running");
    else if (!exp->errorMessage().isEmpty())
        state = QStringLiteral("failed");
    else if (!exp->completedExportPath().isEmpty())
        state = QStringLiteral("completed");
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("exportId"), m_activeExportId},
        {QStringLiteral("state"), state},
        {QStringLiteral("outputKind"), exp->outputKind()},
        {QStringLiteral("isExporting"), exp->isExporting()},
        {QStringLiteral("progress"), exp->exportProgress()},
        {QStringLiteral("statusTitle"), exp->statusTitle()},
        {QStringLiteral("elapsedLabel"), exp->elapsedLabel()},
        {QStringLiteral("remainingLabel"), exp->remainingLabel()},
        {QStringLiteral("outputPath"), exp->outputPath()},
        {QStringLiteral("completedExportPath"), exp->completedExportPath()},
        {QStringLiteral("errorMessage"), exp->errorMessage()},
    };
}

QJsonObject EditorAgentBridge::projectSummaryJson() const {
    if (!m_store)
        return {{QStringLiteral("open"), false}};
    const auto &p = m_store->project();
    const auto &tl = p.timeline;
    const double dur = m_timeline ? m_timeline->duration() : 0.0;
    double fullSrc = std::max(dur, 0.001);
    if (tl.sourceSequence.segments && !tl.sourceSequence.segments->isEmpty()) {
        for (const auto &seg : *tl.sourceSequence.segments)
            fullSrc = std::max(fullSrc, seg.sourceStart + seg.sourceDuration);
    }
    const TimelineMap map(fullSrc, tl.sourceSequence.segments);
    QJsonArray markersArr;
    for (const auto &m : p.recordingMarkers) {
        const double outStart = map.outputTime(m.sourceTime).value_or(m.sourceTime);
        markersArr.append(QJsonObject{
            {QStringLiteral("id"), m.id},
            {QStringLiteral("time"), outStart},
            {QStringLiteral("sourceTime"), m.sourceTime},
            {QStringLiteral("duration"), m.duration},
            {QStringLiteral("label"), m.label},
            {QStringLiteral("kind"), m.kind.isEmpty() ? QStringLiteral("point") : m.kind},
        });
    }
    return {
        {QStringLiteral("open"), true},
        {QStringLiteral("revision"), qint64(m_store->revision())},
        {QStringLiteral("title"), p.title},
        {QStringLiteral("packagePath"), m_packagePath},
        {QStringLiteral("duration"), dur},
        {QStringLiteral("playhead"), m_playback ? m_playback->outputTime() : 0.0},
        {QStringLiteral("canvas"),
         QJsonObject{
             {QStringLiteral("padding"), p.canvas.padding},
             {QStringLiteral("cornerRadius"), p.canvas.cornerRadius},
             {QStringLiteral("backgroundBlur"), p.canvas.backgroundBlur},
         }},
        {QStringLiteral("counts"),
         QJsonObject{
             {QStringLiteral("segments"),
              tl.sourceSequence.segments ? int(tl.sourceSequence.segments->size()) : 1},
             {QStringLiteral("zoomClips"), int(tl.zoomClips.size())},
             {QStringLiteral("subtitleCues"), int(tl.subtitleCues.size())},
             {QStringLiteral("animationClips"), int(tl.animationClips.size())},
             {QStringLiteral("audioClips"), int(tl.audioClips.size())},
             {QStringLiteral("videoClips"), int(tl.videoClips.size())},
             {QStringLiteral("stickerClips"), int(tl.stickerClips.size())},
             {QStringLiteral("recordingMarkers"), int(p.recordingMarkers.size())},
         }},
        {QStringLiteral("recordingMarkers"), markersArr},
    };
}

QJsonObject EditorAgentBridge::timelineSnapshotJson() const {
    if (!m_store)
        return {};
    const auto &p = m_store->project();
    const auto &tl = p.timeline;
    QJsonArray segs;
    if (m_timeline) {
        for (const auto &v : m_timeline->primarySegments())
            segs.append(QJsonObject::fromVariantMap(v.toMap()));
    }
    QJsonArray zooms, subs, anims, stickers, videos, audios, mosaics, screenMotions, cameraMotions;
    for (const auto &z : tl.zoomClips) {
        zooms.append(QJsonObject{{QStringLiteral("id"), z.id},
                                 {QStringLiteral("startTime"), z.startTime},
                                 {QStringLiteral("endTime"), z.endTime},
                                 {QStringLiteral("scale"), z.scale},
                                 {QStringLiteral("x"), z.focus.x},
                                 {QStringLiteral("y"), z.focus.y}});
    }
    for (const auto &s : tl.subtitleCues) {
        subs.append(QJsonObject{{QStringLiteral("id"), s.id},
                                {QStringLiteral("startTime"), s.timing.startTime},
                                {QStringLiteral("duration"), s.timing.duration},
                                {QStringLiteral("text"), s.text}});
    }
    for (const auto &a : tl.animationClips) {
        anims.append(QJsonObject{{QStringLiteral("id"), a.id},
                                 {QStringLiteral("template"), animationTemplateToId(a.templateKind)},
                                 {QStringLiteral("startTime"), a.timing.startTime},
                                 {QStringLiteral("duration"), a.timing.duration},
                                 {QStringLiteral("title"), a.title},
                                 {QStringLiteral("subtitle"), a.subtitle},
                                 {QStringLiteral("x"), a.position.x},
                                 {QStringLiteral("y"), a.position.y},
                                 {QStringLiteral("width"), a.width}});
    }
    for (const auto &st : tl.stickerClips) {
        QJsonObject obj{{QStringLiteral("id"), st.id},
                        {QStringLiteral("startTime"), st.timing.startTime},
                        {QStringLiteral("duration"), st.timing.duration},
                        {QStringLiteral("relativePath"), st.relativePath},
                        {QStringLiteral("x"), st.position.x},
                        {QStringLiteral("y"), st.position.y},
                        {QStringLiteral("width"), st.width},
                        {QStringLiteral("opacity"), st.opacity},
                        {QStringLiteral("rotationDegrees"), st.rotationDegrees},
                        {QStringLiteral("cornerRadius"), st.cornerRadius},
                        {QStringLiteral("isTitle"), st.isTitle()}};
        if (st.titleSpec)
            obj.insert(QStringLiteral("text"), st.titleSpec->text);
        stickers.append(obj);
    }
    for (const auto &vc : tl.videoClips) {
        QJsonObject obj{{QStringLiteral("id"), vc.id},
                        {QStringLiteral("name"), vc.name},
                        {QStringLiteral("sourcePath"), vc.sourcePath},
                        {QStringLiteral("startTime"), vc.timing.startTime},
                        {QStringLiteral("duration"), vc.timing.duration},
                        {QStringLiteral("sourceStart"), vc.sourceStart},
                        {QStringLiteral("playbackRate"), vc.playbackRate},
                        {QStringLiteral("volume"), vc.volume},
                        {QStringLiteral("isMuted"), vc.isMuted},
                        {QStringLiteral("x"), vc.position.x},
                        {QStringLiteral("y"), vc.position.y},
                        {QStringLiteral("width"), vc.width},
                        {QStringLiteral("opacity"), vc.opacity},
                        {QStringLiteral("rotationDegrees"), vc.rotationDegrees}};
        if (vc.mediaRotation)
            obj.insert(QStringLiteral("mediaRotation"), vc.mediaRotation->encode());
        videos.append(obj);
    }
    for (const auto &ac : tl.audioClips) {
        audios.append(QJsonObject{{QStringLiteral("id"), ac.id},
                                  {QStringLiteral("name"), ac.name},
                                  {QStringLiteral("role"), ac.role},
                                  {QStringLiteral("sourcePath"), ac.sourcePath},
                                  {QStringLiteral("startTime"), ac.timing.startTime},
                                  {QStringLiteral("duration"), ac.timing.duration},
                                  {QStringLiteral("sourceStart"), ac.sourceStart},
                                  {QStringLiteral("playbackRate"), ac.playbackRate},
                                  {QStringLiteral("volume"), ac.volume},
                                  {QStringLiteral("isMuted"), ac.isMuted},
                                  {QStringLiteral("ducksUnderSpeech"), ac.ducksUnderSpeech}});
    }
    for (const auto &mc : tl.mosaicClips) {
        mosaics.append(QJsonObject{{QStringLiteral("id"), mc.id},
                                   {QStringLiteral("startTime"), mc.timing.startTime},
                                   {QStringLiteral("duration"), mc.timing.duration},
                                   {QStringLiteral("x"), mc.sourceRect.x},
                                   {QStringLiteral("y"), mc.sourceRect.y},
                                   {QStringLiteral("width"), mc.sourceRect.width},
                                   {QStringLiteral("height"), mc.sourceRect.height},
                                   {QStringLiteral("intensity"), mc.intensity}});
    }
    for (const auto &sm : tl.screenMotionClips) {
        screenMotions.append(QJsonObject{{QStringLiteral("id"), sm.id},
                                         {QStringLiteral("startTime"), sm.timing.startTime},
                                         {QStringLiteral("duration"), sm.timing.duration},
                                         {QStringLiteral("x"), sm.target.position.x},
                                         {QStringLiteral("y"), sm.target.position.y},
                                         {QStringLiteral("scale"), sm.target.scale},
                                         {QStringLiteral("rotationX"), sm.target.rotationX},
                                         {QStringLiteral("rotationY"), sm.target.rotationY},
                                         {QStringLiteral("rotationZ"), sm.target.rotationZ}});
    }
    for (const auto &cm : tl.cameraMotionClips) {
        cameraMotions.append(QJsonObject{{QStringLiteral("id"), cm.id},
                                         {QStringLiteral("startTime"), cm.timing.startTime},
                                         {QStringLiteral("duration"), cm.timing.duration},
                                         {QStringLiteral("x"), cm.target.position.x},
                                         {QStringLiteral("y"), cm.target.position.y},
                                         {QStringLiteral("size"), cm.target.size},
                                         {QStringLiteral("opacity"), cm.target.opacity},
                                         {QStringLiteral("fullscreen"), cm.target.layout.fullscreen}});
    }
    return {
        {QStringLiteral("revision"), qint64(m_store->revision())},
        {QStringLiteral("duration"), m_timeline ? m_timeline->duration() : 0.0},
        {QStringLiteral("playhead"), m_playback ? m_playback->outputTime() : 0.0},
        {QStringLiteral("segments"), segs},
        {QStringLiteral("zoomClips"), zooms},
        {QStringLiteral("screenMotionClips"), screenMotions},
        {QStringLiteral("cameraMotionClips"), cameraMotions},
        {QStringLiteral("mosaicClips"), mosaics},
        {QStringLiteral("stickerClips"), stickers},
        {QStringLiteral("animationClips"), anims},
        {QStringLiteral("videoClips"), videos},
        {QStringLiteral("audioClips"), audios},
        {QStringLiteral("subtitleCues"), subs},
    };
}

QJsonObject EditorAgentBridge::analyzePauseGroupsJson(double minPauseDuration) const {
    if (!m_store)
        return {{QStringLiteral("pauseGroups"), QJsonArray{}},
                {QStringLiteral("programPauseSummary"), QJsonObject{}}};
    const double threshold = std::clamp(minPauseDuration, 0.1, 30.0);
    const auto &p = m_store->project();
    const auto &tl = p.timeline;
    double dur = m_timeline ? m_timeline->duration() : 0.0;
    if (dur <= 0.0 && tl.sourceSequence.segments && !tl.sourceSequence.segments->isEmpty()) {
        double maxEnd = 0.0;
        for (const auto &seg : *tl.sourceSequence.segments)
            maxEnd = std::max(maxEnd, seg.sourceStart + seg.sourceDuration);
        dur = TimelineMap(std::max(maxEnd, 1.0), tl.sourceSequence.segments).duration();
    }
    QVector<QPair<double, double>> speechRanges;
    speechRanges.reserve(tl.subtitleCues.size());
    for (const auto &cue : tl.subtitleCues) {
        const double s = std::max(0.0, cue.timing.startTime);
        const double e = s + std::max(0.0, cue.timing.duration);
        if (e > s)
            speechRanges.push_back({s, e});
    }
    std::sort(speechRanges.begin(), speechRanges.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    QVector<QPair<double, double>> merged;
    for (const auto &r : speechRanges) {
        if (merged.isEmpty() || r.first > merged.back().second)
            merged.push_back(r);
        else
            merged.back().second = std::max(merged.back().second, r.second);
    }
    QJsonArray groups;
    int nextId = 1;
    double totalDur = 0.0;
    auto pushGap = [&](double s, double e, const QString &source) {
        const double d = e - s;
        if (d + 1e-6 < threshold)
            return;
        totalDur += d;
        groups.append(QJsonObject{
            {QStringLiteral("id"), nextId++},
            {QStringLiteral("startTime"), s},
            {QStringLiteral("endTime"), e},
            {QStringLiteral("duration"), d},
            {QStringLiteral("source"), source},
        });
    };
    if (!merged.isEmpty()) {
        pushGap(0.0, merged.first().first, QStringLiteral("subtitleGap"));
        for (qsizetype i = 0; i + 1 < merged.size(); ++i)
            pushGap(merged[i].second, merged[i + 1].first, QStringLiteral("subtitleGap"));
        if (dur > merged.last().second)
            pushGap(merged.last().second, dur, QStringLiteral("subtitleGap"));
    }
    const QJsonObject bySource{
        {QStringLiteral("subtitleGap"),
         QJsonObject{{QStringLiteral("count"), int(groups.size())},
                     {QStringLiteral("duration"), totalDur}}},
    };
    return {
        {QStringLiteral("revision"), qint64(m_store->revision())},
        {QStringLiteral("minPauseDuration"), threshold},
        {QStringLiteral("pauseGroups"), groups},
        {QStringLiteral("programPauseSummary"),
         QJsonObject{{QStringLiteral("totalCount"), int(groups.size())},
                     {QStringLiteral("totalDuration"), totalDur},
                     {QStringLiteral("bySource"), bySource}}},
    };
}

QJsonObject EditorAgentBridge::applySingleAction(const QJsonObject &action,
                                                 RecorderProject &working, QStringList &notes,
                                                 bool &needsSeek, double &seekTarget,
                                                 QVariantList &inkRanges, double &inspectionTime) {
    const QString type = action.value(QStringLiteral("type")).toString();
    const double dur = m_timeline ? std::max(m_timeline->duration(), 1.0) : 10.0;
    const double fullSrc = m_timeline ? m_timeline->fullSourceDuration() : dur;
    const double playhead = m_playback ? m_playback->outputTime() : 0.0;

    if (type == QLatin1String("seek")) {
        seekTarget = std::clamp(action.value(QStringLiteral("time")).toDouble(0.0), 0.0, dur);
        needsSeek = true;
        inspectionTime = seekTarget;
        notes.push_back(QStringLiteral("定位到 %1s").arg(seekTarget, 0, 'f', 2));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("addSubtitle")) {
        SubtitleCue cue;
        const double rawStart = action.contains(QStringLiteral("startTime"))
                                    ? action.value(QStringLiteral("startTime")).toDouble(playhead)
                                    : action.value(QStringLiteral("start")).toDouble(playhead);
        const double st = std::clamp(rawStart, 0.0, std::max(dur - 0.1, 0.0));
        double rawDuration = 2.5;
        if (action.contains(QStringLiteral("duration"))) {
            rawDuration = action.value(QStringLiteral("duration")).toDouble(2.5);
        } else if (action.contains(QStringLiteral("end"))) {
            const double endVal = action.value(QStringLiteral("end")).toDouble(st + 2.5);
            if (endVal > st)
                rawDuration = endVal - st;
        }
        const double d = std::clamp(rawDuration, 0.2, std::max(dur - st, 0.2));
        cue.timing = OverlayTiming{st, d};
        cue.text = action.value(QStringLiteral("text")).toString(QStringLiteral("字幕文本")).trimmed();
        const QString sec = action.value(QStringLiteral("secondaryText")).toString().trimmed();
        if (!sec.isEmpty())
            cue.secondaryText = sec;
        working.timeline.subtitleCues.push_back(cue);
        std::stable_sort(working.timeline.subtitleCues.begin(), working.timeline.subtitleCues.end(),
                         [](const SubtitleCue &a, const SubtitleCue &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        notes.push_back(QStringLiteral("添加字幕「%1」").arg(cue.text.left(20)));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), cue.id}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("importSrt")) {
        const auto cues = SubtitleSrt::parse(action.value(QStringLiteral("srt")).toString());
        if (cues.isEmpty())
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("SRT 内容为空或格式无效")}};
        for (const auto &c : cues)
            working.timeline.subtitleCues.push_back(c);
        std::stable_sort(working.timeline.subtitleCues.begin(), working.timeline.subtitleCues.end(),
                         [](const SubtitleCue &a, const SubtitleCue &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        notes.push_back(QStringLiteral("导入 %1 条 SRT 字幕").arg(cues.size()));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("count"), int(cues.size())},
                {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("cleanSubtitles")) {
        int modified = 0;
        for (auto &c : working.timeline.subtitleCues) {
            const QString cleaned = cleanSubtitleLine(c.text);
            if (cleaned != c.text) {
                c.text = cleaned;
                ++modified;
            }
        }
        working.timeline.subtitleCues.removeIf(
            [](const SubtitleCue &c) { return c.text.trimmed().isEmpty(); });
        notes.push_back(QStringLiteral("清理字幕标点与空白（更新 %1 条）").arg(modified));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("modified"), modified},
                {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setSubtitleStyle")) {
        if (!working.timeline.subtitleStyle)
            working.timeline.subtitleStyle = SubtitleStyle{};
        auto &st = *working.timeline.subtitleStyle;
        if (action.contains(QStringLiteral("fontScale")))
            st.fontScale = std::clamp(action.value(QStringLiteral("fontScale")).toDouble(st.fontScale), 0.015, 0.12);
        if (action.contains(QStringLiteral("bottomMargin")))
            st.bottomMargin = std::clamp(action.value(QStringLiteral("bottomMargin")).toDouble(st.bottomMargin), 0.01, 0.45);
        if (action.contains(QStringLiteral("backgroundOpacity")))
            st.backgroundOpacity = std::clamp(action.value(QStringLiteral("backgroundOpacity")).toDouble(st.backgroundOpacity), 0.0, 1.0);
        if (action.contains(QStringLiteral("strokeWidth")))
            st.strokeWidth = std::clamp(action.value(QStringLiteral("strokeWidth")).toDouble(st.strokeWidth), 0.0, 8.0);
        if (action.contains(QStringLiteral("bold")))
            st.bold = action.value(QStringLiteral("bold")).toBool(st.bold);
        if (action.contains(QStringLiteral("position"))) {
            const QString pos = action.value(QStringLiteral("position")).toString();
            if (pos == QLatin1String("top")) st.position = SubtitlePosition::top;
            else if (pos == QLatin1String("center")) st.position = SubtitlePosition::center;
            else st.position = SubtitlePosition::bottom;
        }
        if (action.contains(QStringLiteral("textColor"))) {
            if (const auto col = HexColor::parse(action.value(QStringLiteral("textColor")).toString()))
                st.textColor = *col;
        }
        notes.push_back(QStringLiteral("更新全片字幕样式"));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("addZoom")) {
        const double st = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead),
                                     0.0, std::max(dur - 0.2, 0.0));
        const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(2.0), 0.3,
                                    std::max(dur - st, 0.3));
        const double scale = std::clamp(action.value(QStringLiteral("scale")).toDouble(1.8), 1.1, 4.0);
        const double fx = std::clamp(action.value(QStringLiteral("focusX")).toDouble(0.5), 0.0, 1.0);
        const double fy = std::clamp(action.value(QStringLiteral("focusY")).toDouble(0.5), 0.0, 1.0);
        const auto fitted = EditorTimelineMath::fitZoomClip(
            st, st + d, working.timeline.zoomClips, dur, scale, {fx, fy}, ZoomOrigin::manual,
            working.motion.defaultZoomEasing, working.motion.defaultZoomTransitionDuration);
        if (!fitted) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("该区间已有缩放片段，无法插入")}};
        }
        working.timeline.zoomClips.push_back(*fitted);
        EditorTimelineMath::normalizeZoomOrder(working.timeline.zoomClips);
        notes.push_back(QStringLiteral("添加 %1× 重点放大").arg(scale, 0, 'f', 1));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), fitted->id}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("addAnimation")) {
        AnimationClip anim;
        const double st = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead),
                                     0.0, std::max(dur - 0.2, 0.0));
        const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0), 0.4,
                                    std::max(dur - st, 0.4));
        anim.timing = OverlayTiming{st, d};
        anim.templateKind =
            animationTemplateFromId(action.value(QStringLiteral("template")).toString(QStringLiteral("lowerThird")));
        anim.title = action.value(QStringLiteral("title")).toString(QStringLiteral("重点标注"));
        anim.subtitle = action.value(QStringLiteral("subtitle")).toString();
        anim.badgeText = action.value(QStringLiteral("badgeText")).toString(QStringLiteral("01"));
        anim.htmlSource = action.value(QStringLiteral("htmlSource")).toString();
        anim.position = {
            std::clamp(action.value(QStringLiteral("x")).toDouble(
                           anim.templateKind == AnimationTemplate::headline ? 0.5 : 0.5),
                       0.05, 0.95),
            std::clamp(action.value(QStringLiteral("y")).toDouble(
                           anim.templateKind == AnimationTemplate::headline     ? 0.22
                           : anim.templateKind == AnimationTemplate::quoteCard ? 0.50
                                                                               : 0.82),
                       0.08, 0.92),
        };
        anim.width = std::clamp(action.value(QStringLiteral("width")).toDouble(0.44), 0.16, 0.95);
        if (action.contains(QStringLiteral("accentColor")))
            if (const auto c = HexColor::parse(action.value(QStringLiteral("accentColor")).toString()))
                anim.accentColor = *c;
        working.timeline.animationClips.push_back(anim);
        notes.push_back(QStringLiteral("添加动效「%1」").arg(anim.title.left(18)));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), anim.id}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("splitSegment")) {
        const double t = action.value(QStringLiteral("time")).toDouble(playhead);
        const QString newId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        working.timeline = splitPrimarySegment(working.timeline, t, newId, fullSrc);
        notes.push_back(QStringLiteral("在 %1s 处分割主片段").arg(t, 0, 'f', 2));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), newId}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setSegmentRate")) {
        const QString segId = resolveSegmentId(working, action, fullSrc);
        const double rate = std::clamp(action.value(QStringLiteral("rate")).toDouble(1.5), 1.0, 8.0);
        working.timeline = settingPlaybackRate(working.timeline, segId, rate, fullSrc);
        notes.push_back(QStringLiteral("设置片段倍速为 %1×").arg(rate, 0, 'f', 1));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setSegmentTransition")) {
        const QString segId = resolveSegmentId(working, action, fullSrc);
        const QString kind = action.value(QStringLiteral("kind")).toString(QStringLiteral("smoothSettle"));
        SegmentTransition tr;
        tr.kind = kind == QLatin1String("none")         ? SegmentTransitionKind::none
                : kind == QLatin1String("dipToBlack")   ? SegmentTransitionKind::dipToBlack
                                                        : SegmentTransitionKind::smoothSettle;
        tr.duration = std::clamp(action.value(QStringLiteral("duration")).toDouble(0.24), 0.05, 2.0);
        working.timeline.segmentTransitions[segId] = tr;
        notes.push_back(QStringLiteral("设置片段过渡为 %1").arg(kind));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setSegmentStyle")) {
        const QString segId = resolveSegmentId(working, action, fullSrc);
        if (!working.timeline.segmentSceneStyles.contains(segId)) {
            working.timeline.segmentSceneStyles[segId] = SegmentSceneStyle::capture(
                working.canvas, working.camera, working.cursorStyle, working.motion);
        }
        auto &st = working.timeline.segmentSceneStyles[segId];
        if (action.contains(QStringLiteral("padding")))
            st.canvas.padding = std::clamp(action.value(QStringLiteral("padding")).toDouble(st.canvas.padding), 0.0, 400.0);
        if (action.contains(QStringLiteral("cornerRadius")))
            st.canvas.cornerRadius = std::clamp(action.value(QStringLiteral("cornerRadius")).toDouble(st.canvas.cornerRadius), 0.0, 200.0);
        if (action.contains(QStringLiteral("backgroundBlur")))
            st.canvas.backgroundBlur = std::clamp(action.value(QStringLiteral("backgroundBlur")).toDouble(st.canvas.backgroundBlur), 0.0, 60.0);
        if (action.contains(QStringLiteral("cameraHidden")))
            st.camera.isHidden = action.value(QStringLiteral("cameraHidden")).toBool(st.camera.isHidden);
        notes.push_back(QStringLiteral("更新分段独立外观"));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setCanvasStyle")) {
        if (action.contains(QStringLiteral("padding")))
            working.canvas.padding = std::clamp(action.value(QStringLiteral("padding")).toDouble(working.canvas.padding), 0.0, 400.0);
        if (action.contains(QStringLiteral("cornerRadius")))
            working.canvas.cornerRadius = std::clamp(action.value(QStringLiteral("cornerRadius")).toDouble(working.canvas.cornerRadius), 0.0, 200.0);
        if (action.contains(QStringLiteral("backgroundBlur")))
            working.canvas.backgroundBlur = std::clamp(action.value(QStringLiteral("backgroundBlur")).toDouble(working.canvas.backgroundBlur), 0.0, 60.0);
        notes.push_back(QStringLiteral("更新画布外观"));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("setAudioDucking")) {
        const QString clipId = action.value(QStringLiteral("clipId")).toString();
        const bool ducks = action.value(QStringLiteral("ducksUnderSpeech")).toBool(true);
        for (auto &a : working.timeline.audioClips) {
            if (clipId.isEmpty() || a.id == clipId)
                a.ducksUnderSpeech = ducks;
        }
        notes.push_back(ducks ? QStringLiteral("开启音频人声自动避让") : QStringLiteral("关闭音频人声避让"));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("removeClips")) {
        QSet<QString> wanted;
        for (const auto &v : action.value(QStringLiteral("ids")).toArray()) {
            const QString id = v.toString().trimmed();
            if (!id.isEmpty())
                wanted.insert(id);
        }
        if (wanted.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("ids 列表不能为空")}};
        }
        // Verify every requested ID exists before mutating to prevent partial deletion.
        auto &tl = working.timeline;
        QSet<QString> zoomIds, screenMotionIds, cameraMotionIds;
        int foundCount = 0;
        for (const auto &c : tl.zoomClips) if (wanted.contains(c.id)) { zoomIds.insert(c.id); ++foundCount; }
        for (const auto &c : tl.screenMotionClips) if (wanted.contains(c.id)) { screenMotionIds.insert(c.id); ++foundCount; }
        for (const auto &c : tl.cameraMotionClips) if (wanted.contains(c.id)) { cameraMotionIds.insert(c.id); ++foundCount; }
        for (const auto &c : tl.mosaicClips) if (wanted.contains(c.id)) ++foundCount;
        for (const auto &c : tl.animationClips) if (wanted.contains(c.id)) ++foundCount;
        for (const auto &c : tl.stickerClips) if (wanted.contains(c.id)) ++foundCount;
        for (const auto &c : tl.videoClips) if (wanted.contains(c.id)) ++foundCount;
        for (const auto &c : tl.audioClips) if (wanted.contains(c.id)) ++foundCount;
        for (const auto &c : tl.subtitleCues) if (wanted.contains(c.id)) ++foundCount;
        if (foundCount != wanted.size()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"),
                     QStringLiteral("部分片段不存在或已被修改，未执行删除，请重新读取时间线")}};
        }
        const double defaultReturn = working.motion.defaultZoomTransitionDuration;
        removeZoomClipsFromTimeline(tl, zoomIds, defaultReturn);
        for (const QString &id : screenMotionIds)
            tl = removingScreenMotion(tl, id, defaultReturn);
        for (const QString &id : cameraMotionIds)
            tl = removingCameraMotion(tl, id, defaultReturn);
        tl.mosaicClips.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        tl.animationClips.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        tl.stickerClips.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        tl.videoClips.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        tl.audioClips.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        tl.subtitleCues.removeIf([&](const auto &c) { return wanted.contains(c.id); });
        notes.push_back(QStringLiteral("删除 %1 个片段并恢复相邻运镜").arg(wanted.size()));
        return {{QStringLiteral("type"), type}, {QStringLiteral("removed"), int(wanted.size())}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("cutTimeline") || type == QLatin1String("timeline.cut")) {
        QVector<QPair<double, double>> rawCuts;
        if (action.value(QStringLiteral("ranges")).isArray()) {
            for (const auto &v : action.value(QStringLiteral("ranges")).toArray()) {
                const auto obj = v.toObject();
                const double s = obj.contains(QStringLiteral("startTime"))
                                     ? obj.value(QStringLiteral("startTime")).toDouble(-1.0)
                                     : obj.value(QStringLiteral("start")).toDouble(-1.0);
                const double e = obj.contains(QStringLiteral("endTime"))
                                     ? obj.value(QStringLiteral("endTime")).toDouble(-1.0)
                                     : obj.value(QStringLiteral("end")).toDouble(-1.0);
                if (e > s && s >= 0.0)
                    rawCuts.push_back({s, e});
            }
        }
        if (action.value(QStringLiteral("pauseGroups")).isArray()) {
            const QJsonObject analyzed =
                analyzePauseGroupsJson(action.value(QStringLiteral("minPauseDuration")).toDouble(0.6));
            QHash<int, QPair<double, double>> groupLookup;
            for (const auto &gVal : analyzed.value(QStringLiteral("pauseGroups")).toArray()) {
                const auto g = gVal.toObject();
                groupLookup.insert(g.value(QStringLiteral("id")).toInt(),
                                   {g.value(QStringLiteral("startTime")).toDouble(),
                                    g.value(QStringLiteral("endTime")).toDouble()});
            }
            for (const auto &reqVal : action.value(QStringLiteral("pauseGroups")).toArray()) {
                const auto req = reqVal.toObject();
                const int id = req.value(QStringLiteral("id")).toInt(-1);
                if (!groupLookup.contains(id)) {
                    return {{QStringLiteral("type"), type},
                            {QStringLiteral("ok"), false},
                            {QStringLiteral("error"),
                             QStringLiteral("未找到停顿分组 id=%1，请先调用停顿分析").arg(id)}};
                }
                const auto [gs, ge] = groupLookup.value(id);
                const double keep = std::max(0.0, req.value(QStringLiteral("keep")).toDouble(0.0));
                const double cutStart = gs + keep * 0.5;
                const double cutEnd = ge - keep * 0.5;
                if (cutEnd - cutStart >= 0.05)
                    rawCuts.push_back({cutStart, cutEnd});
            }
        }
        if (rawCuts.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("未提供有效的剪除区间或 pauseGroups")}};
        }
        // Clamp, sort ascending, merge overlaps, then apply right-to-left.
        double resolvedFullSrc = fullSrc;
        if (working.timeline.sourceSequence.segments && !working.timeline.sourceSequence.segments->isEmpty()) {
            for (const auto &seg : *working.timeline.sourceSequence.segments)
                resolvedFullSrc = std::max(resolvedFullSrc, seg.sourceStart + seg.sourceDuration);
        }
        const double currentDur = TimelineMap(resolvedFullSrc, working.timeline.sourceSequence.segments).duration();
        QVector<QPair<double, double>> clamped;
        for (const auto &[s, e] : rawCuts) {
            const double cs = std::clamp(s, 0.0, currentDur);
            const double ce = std::clamp(e, 0.0, currentDur);
            if (ce - cs >= 0.05)
                clamped.push_back({cs, ce});
        }
        std::sort(clamped.begin(), clamped.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
        QVector<QPair<double, double>> merged;
        for (const auto &c : clamped) {
            if (merged.isEmpty() || c.first > merged.back().second + 0.02)
                merged.push_back(c);
            else
                merged.back().second = std::max(merged.back().second, c.second);
        }
        double totalCut = 0.0;
        QJsonArray cutRangesJson;
        for (qsizetype i = merged.size() - 1; i >= 0; --i) {
            const double cs = merged[i].first;
            const double ce = merged[i].second;
            const double liveDur = TimelineMap(resolvedFullSrc, working.timeline.sourceSequence.segments).duration();
            if (cs <= 0.02 && ce >= liveDur - 0.02) {
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("不能剪除整个主轨")}};
            }
            if (ce < liveDur - 0.02) {
                working.timeline = splitPrimarySegment(
                    working.timeline, ce, QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper(),
                    resolvedFullSrc);
            }
            if (cs > 0.02) {
                working.timeline = splitPrimarySegment(
                    working.timeline, cs, QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper(),
                    resolvedFullSrc);
            }
            const auto mapAfterSplit = TimelineMap(resolvedFullSrc, working.timeline.sourceSequence.segments);
            QStringList idsToRemove;
            for (const auto &seg : mapAfterSplit.segments()) {
                const double mid = 0.5 * (seg.outputStart + seg.outputEnd());
                if (mid >= cs - 0.01 && mid <= ce + 0.01)
                    idsToRemove.push_back(seg.id);
            }
            for (qsizetype r = idsToRemove.size() - 1; r >= 0; --r) {
                working.timeline = removePrimarySegment(
                    working.timeline, idsToRemove[r], resolvedFullSrc,
                    working.motion.defaultZoomTransitionDuration);
            }
            totalCut += (ce - cs);
            cutRangesJson.prepend(QJsonObject{{QStringLiteral("startTime"), cs}, {QStringLiteral("endTime"), ce}});
        }
        notes.push_back(QStringLiteral("剪除 %1 处区间（共 %2s）").arg(merged.size()).arg(totalCut, 0, 'f', 2));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("cutCount"), int(merged.size())},
                {QStringLiteral("cutDuration"), totalCut},
                {QStringLiteral("cutRanges"), cutRangesJson}};
    }
    if (type == QLatin1String("media_list")) {
        QJsonArray sourcesArr, assetsArr, foldersArr, soundtracksArr;
        for (const auto &s : working.additionalSources) {
            sourcesArr.append(QJsonObject{
                {QStringLiteral("id"), s.id},
                {QStringLiteral("name"), s.title},
                {QStringLiteral("relativePath"), s.media.screen.relativePath},
                {QStringLiteral("duration"), s.duration},
            });
        }
        for (const auto &a : working.timeline.mediaAssets) {
            QJsonObject obj{
                {QStringLiteral("id"), a.id},
                {QStringLiteral("name"), a.name},
                {QStringLiteral("kind"), mediaKindToString(a.kind)},
                {QStringLiteral("relativePath"), a.relativePath},
                {QStringLiteral("duration"), a.duration},
            };
            if (a.folderId && !a.folderId->isEmpty())
                obj.insert(QStringLiteral("folderId"), *a.folderId);
            assetsArr.append(obj);
        }
        for (const auto &f : working.timeline.mediaFolders) {
            foldersArr.append(QJsonObject{
                {QStringLiteral("id"), f.id},
                {QStringLiteral("name"), f.name},
            });
        }
        if (m_owner && m_owner->library()) {
            for (const auto &v : m_owner->library()->builtInSoundtracks())
                soundtracksArr.append(QJsonObject::fromVariantMap(v.toMap()));
        }
        notes.push_back(QStringLiteral("读取素材库（%1 个素材）").arg(assetsArr.size()));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("recordingSources"), sourcesArr},
                {QStringLiteral("mediaAssets"), assetsArr},
                {QStringLiteral("mediaFolders"), foldersArr},
                {QStringLiteral("builtInSoundtracks"), soundtracksArr}};
    }
    if (type == QLatin1String("media_import")) {
        if (m_packagePath.trimmed().isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("当前未打开有效项目包")}};
        }
        const QString srcPath = action.value(QStringLiteral("path")).toString().trimmed();
        const QFileInfo fi(srcPath);
        if (srcPath.isEmpty() || !fi.exists() || !fi.isFile()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("待导入文件不存在或不是有效文件")}};
        }
        const QString relDir = QStringLiteral("media/imported");
        const QString absDir = QDir(m_packagePath).filePath(relDir);
        if (!QDir().mkpath(absDir)) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("无法创建项目导入目录")}};
        }
        const QString assetId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        const QString safeBase = ProjectMediaExchange::sanitizedFilename(fi.completeBaseName());
        QString safeSuffix;
        for (const QChar ch : fi.suffix()) {
            if ((ch >= QLatin1Char('A') && ch <= QLatin1Char('Z')) ||
                (ch >= QLatin1Char('a') && ch <= QLatin1Char('z')) ||
                (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))) {
                safeSuffix.append(ch.toLower());
                if (safeSuffix.size() >= 12)
                    break;
            }
        }
        const QString dstName =
            safeBase + QLatin1Char('_') + assetId.left(6).toLower() +
            (safeSuffix.isEmpty() ? QString{} : QLatin1Char('.') + safeSuffix);
        const QString dstPath = QDir(absDir).filePath(dstName);
        const auto canonicalKey = [](const QString &p) {
            const QString canon = QFileInfo(p).canonicalFilePath();
            return QDir::cleanPath(canon.isEmpty() ? QFileInfo(p).absoluteFilePath() : canon);
        };
        if (canonicalKey(srcPath).compare(canonicalKey(dstPath), Qt::CaseInsensitive) != 0) {
            const QStorageInfo storage(absDir);
            if (storage.isValid() && storage.bytesAvailable() >= 0 &&
                storage.bytesAvailable() < fi.size() + (1024LL * 1024)) {
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("磁盘可用空间不足，无法导入素材")}};
            }
            const QString tempPath = QDir(absDir).filePath(
                QStringLiteral(".import-%1.tmp").arg(assetId.left(12).toLower()));
            if (!QFile::copy(srcPath, tempPath) ||
                !ProjectStore::replaceFileAtomically(tempPath, dstPath)) {
                QFile::remove(tempPath);
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("复制素材文件失败")}};
            }
        }
        ProjectMediaAsset asset;
        asset.id = assetId;
        asset.name = action.value(QStringLiteral("name")).toString(fi.fileName()).trimmed();
        if (asset.name.isEmpty())
            asset.name = fi.fileName();
        asset.relativePath = relDir + QLatin1Char('/') + dstName;
        asset.kind = inferMediaAssetKind(dstPath);
        asset.duration = std::max(0.0, action.value(QStringLiteral("duration")).toDouble(0.0));
        const QString folderId = action.value(QStringLiteral("folderId")).toString().trimmed();
        if (!folderId.isEmpty())
            asset.folderId = folderId;
        working.timeline.mediaAssets.push_back(asset);
        notes.push_back(QStringLiteral("导入素材「%1」").arg(asset.name));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("assetId"), asset.id},
                {QStringLiteral("relativePath"), asset.relativePath},
                {QStringLiteral("kind"), mediaKindToString(asset.kind)}};
    }
    if (type == QLatin1String("image_download")) {
        const QString url = action.value(QStringLiteral("url")).toString().trimmed();
        const QString prefName = action.value(QStringLiteral("name")).toString().trimmed();
        AgentMediaDownloader::DownloadResult dl;
        if (action.value(QStringLiteral("_preDownloaded")).toBool(false)) {
            dl.ok = action.value(QStringLiteral("_preDownloadedOk")).toBool(false);
            dl.localPath = action.value(QStringLiteral("_preDownloadedLocalPath")).toString();
            dl.relativePath = action.value(QStringLiteral("_preDownloadedRelativePath")).toString();
            dl.error = action.value(QStringLiteral("_preDownloadedError")).toString();
        } else {
            dl = AgentMediaDownloader::downloadToPackage(
                url, m_packagePath, AgentMediaDownloader::MediaKind::image, prefName);
        }
        if (!dl.ok) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), dl.error}};
        }
        ProjectMediaAsset asset;
        asset.name = prefName.isEmpty() ? QFileInfo(dl.localPath).fileName() : prefName;
        asset.relativePath = dl.relativePath;
        asset.kind = ProjectMediaAsset::Kind::image;
        working.timeline.mediaAssets.push_back(asset);
        QString stickerId;
        if (action.value(QStringLiteral("placeOnTimeline")).toBool(false) ||
            action.contains(QStringLiteral("startTime"))) {
            StickerClip st;
            const double start = std::clamp(
                action.value(QStringLiteral("startTime")).toDouble(playhead), 0.0,
                std::max(dur - 0.2, 0.0));
            const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0),
                                        0.3, std::max(dur - start, 0.3));
            st.timing = OverlayTiming{start, d};
            st.relativePath = dl.relativePath;
            st.position = {std::clamp(action.value(QStringLiteral("x")).toDouble(0.5), 0.05, 0.95),
                           std::clamp(action.value(QStringLiteral("y")).toDouble(0.5), 0.05, 0.95)};
            st.width = std::clamp(action.value(QStringLiteral("width")).toDouble(0.32), 0.08, 0.95);
            working.timeline.stickerClips.push_back(st);
            stickerId = st.id;
            inspectionTime = start;
            appendInkRange(inkRanges, start, start + d, QStringLiteral("overlay"),
                           QStringLiteral("edit"), QStringLiteral("下载图片贴纸"));
        }
        notes.push_back(QStringLiteral("下载图片「%1」").arg(asset.name));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("assetId"), asset.id},
                {QStringLiteral("stickerId"), stickerId},
                {QStringLiteral("relativePath"), dl.relativePath}};
    }
    if (type == QLatin1String("sound_download")) {
        const QString url = action.value(QStringLiteral("url")).toString().trimmed();
        const QString prefName = action.value(QStringLiteral("name")).toString().trimmed();
        AgentMediaDownloader::DownloadResult dl;
        if (action.value(QStringLiteral("_preDownloaded")).toBool(false)) {
            dl.ok = action.value(QStringLiteral("_preDownloadedOk")).toBool(false);
            dl.localPath = action.value(QStringLiteral("_preDownloadedLocalPath")).toString();
            dl.relativePath = action.value(QStringLiteral("_preDownloadedRelativePath")).toString();
            dl.error = action.value(QStringLiteral("_preDownloadedError")).toString();
        } else {
            dl = AgentMediaDownloader::downloadToPackage(
                url, m_packagePath, AgentMediaDownloader::MediaKind::audio, prefName);
        }
        if (!dl.ok) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), dl.error}};
        }
        ProjectMediaAsset asset;
        asset.name = prefName.isEmpty() ? QFileInfo(dl.localPath).fileName() : prefName;
        asset.relativePath = dl.relativePath;
        asset.kind = ProjectMediaAsset::Kind::audio;
        asset.duration = std::max(0.5, action.value(QStringLiteral("duration")).toDouble(3.0));
        working.timeline.mediaAssets.push_back(asset);
        QString clipId;
        if (action.value(QStringLiteral("placeOnTimeline")).toBool(false) ||
            action.contains(QStringLiteral("startTime"))) {
            AudioClip clip;
            const double start = std::clamp(
                action.value(QStringLiteral("startTime")).toDouble(playhead), 0.0,
                std::max(dur - 0.1, 0.0));
            const double d = std::clamp(
                action.value(QStringLiteral("duration")).toDouble(asset.duration), 0.1,
                std::max(dur - start, 0.1));
            clip.timing = OverlayTiming{start, d};
            clip.sourcePath = dl.relativePath;
            clip.name = asset.name;
            clip.role = action.value(QStringLiteral("role")).toString(QStringLiteral("sfx"));
            clip.volume = std::clamp(action.value(QStringLiteral("volume")).toDouble(0.85), 0.0, 2.0);
            working.timeline.audioClips.push_back(clip);
            clipId = clip.id;
            inspectionTime = start;
            appendInkRange(inkRanges, start, start + d, QStringLiteral("audio"),
                           QStringLiteral("edit"), QStringLiteral("下载音频"));
        }
        notes.push_back(QStringLiteral("下载音频「%1」").arg(asset.name));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("assetId"), asset.id},
                {QStringLiteral("clipId"), clipId},
                {QStringLiteral("relativePath"), dl.relativePath}};
    }
    if (type == QLatin1String("sound_synth")) {
        SoundSynthParams sp;
        sp.preset = action.value(QStringLiteral("preset")).toString(QStringLiteral("whoosh")).trimmed();
        sp.duration = action.value(QStringLiteral("duration")).toDouble(0.0);
        sp.pitchHz = action.value(QStringLiteral("pitchHz")).toDouble(0.0);
        sp.gain = action.value(QStringLiteral("gain")).toDouble(0.82);
        const QString sfxId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8).toLower();
        const QString relPath =
            QStringLiteral("media/sfx/%1_%2.wav").arg(sp.preset.isEmpty() ? QStringLiteral("whoosh") : sp.preset, sfxId);
        const QString absPath = QDir(m_packagePath).filePath(relPath);
        QString synthErr;
        if (!SoundSynth::writeWavFile(absPath, sp, &synthErr)) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), synthErr}};
        }
        const double clipDur = std::max(0.1, sp.duration > 0.0 ? sp.duration : 0.45);
        ProjectMediaAsset asset;
        asset.name = QStringLiteral("SFX %1").arg(sp.preset);
        asset.relativePath = relPath;
        asset.kind = ProjectMediaAsset::Kind::audio;
        asset.duration = clipDur;
        working.timeline.mediaAssets.push_back(asset);

        QString clipId;
        if (action.value(QStringLiteral("addToTimeline")).toBool(true)) {
            AudioClip clip;
            const double start = std::clamp(
                action.value(QStringLiteral("startTime")).toDouble(playhead), 0.0,
                std::max(dur - 0.05, 0.0));
            clip.timing = OverlayTiming{start, std::min(clipDur, std::max(dur - start, 0.1))};
            clip.sourcePath = relPath;
            clip.name = asset.name;
            clip.role = QStringLiteral("sfx");
            clip.volume = std::clamp(action.value(QStringLiteral("volume")).toDouble(0.9), 0.0, 2.0);
            working.timeline.audioClips.push_back(clip);
            clipId = clip.id;
            inspectionTime = start;
            appendInkRange(inkRanges, start, start + clip.timing.duration, QStringLiteral("audio"),
                           QStringLiteral("edit"), QStringLiteral("合成音效 %1").arg(sp.preset));
        }
        notes.push_back(QStringLiteral("合成音效「%1」").arg(sp.preset));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("assetId"), asset.id},
                {QStringLiteral("clipId"), clipId},
                {QStringLiteral("relativePath"), relPath}};
    }
    if (type == QLatin1String("timeline_add_audio")) {
        const QString srcPath = action.value(QStringLiteral("sourcePath")).toString().trimmed();
        if (srcPath.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("sourcePath 不能为空")}};
        }
        AudioClip clip;
        const double start = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead),
                                        0.0, std::max(dur - 0.1, 0.0));
        const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0), 0.1,
                                    std::max(dur - start, 0.1));
        clip.timing = OverlayTiming{start, d};
        clip.sourcePath = srcPath;
        clip.sourceStart = std::max(0.0, action.value(QStringLiteral("sourceStart")).toDouble(0.0));
        clip.volume = std::clamp(action.value(QStringLiteral("volume")).toDouble(1.0), 0.0, 2.0);
        clip.role = action.value(QStringLiteral("role")).toString(QStringLiteral("bgm"));
        clip.name = action.value(QStringLiteral("name")).toString(QFileInfo(srcPath).fileName());
        clip.ducksUnderSpeech = action.value(QStringLiteral("ducksUnderSpeech")).toBool(false);
        working.timeline.audioClips.push_back(clip);
        inspectionTime = start;
        appendInkRange(inkRanges, start, start + d, QStringLiteral("audio"),
                       QStringLiteral("edit"), QStringLiteral("添加音频"));
        notes.push_back(QStringLiteral("添加音频片段「%1」").arg(clip.name));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), clip.id}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("timeline_add_video")) {
        const QString srcPath = action.value(QStringLiteral("sourcePath")).toString().trimmed();
        if (srcPath.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("sourcePath 不能为空")}};
        }
        VideoClip clip;
        const double start = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead),
                                        0.0, std::max(dur - 0.1, 0.0));
        const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0), 0.2,
                                    std::max(dur - start, 0.2));
        clip.timing = OverlayTiming{start, d};
        clip.sourcePath = srcPath;
        clip.sourceStart = std::max(0.0, action.value(QStringLiteral("sourceStart")).toDouble(0.0));
        clip.volume = std::clamp(action.value(QStringLiteral("volume")).toDouble(1.0), 0.0, 2.0);
        clip.position = {std::clamp(action.value(QStringLiteral("x")).toDouble(0.5), 0.05, 0.95),
                         std::clamp(action.value(QStringLiteral("y")).toDouble(0.5), 0.05, 0.95)};
        clip.width = std::clamp(action.value(QStringLiteral("width")).toDouble(0.42), 0.12, 1.0);
        clip.name = action.value(QStringLiteral("name")).toString(QFileInfo(srcPath).fileName());
        working.timeline.videoClips.push_back(clip);
        inspectionTime = start;
        appendInkRange(inkRanges, start, start + d, QStringLiteral("overlay"),
                       QStringLiteral("edit"), QStringLiteral("添加画中画视频"));
        notes.push_back(QStringLiteral("添加视频片段「%1」").arg(clip.name));
        return {{QStringLiteral("type"), type}, {QStringLiteral("id"), clip.id}, {QStringLiteral("ok"), true}};
    }
    if (type == QLatin1String("subtitles_get")) {
        QJsonArray arr;
        for (const auto &c : working.timeline.subtitleCues) {
            QJsonObject obj{
                {QStringLiteral("id"), c.id},
                {QStringLiteral("startTime"), c.timing.startTime},
                {QStringLiteral("duration"), c.timing.duration},
                {QStringLiteral("text"), c.text},
                {QStringLiteral("manuallyEdited"), c.manuallyEdited},
            };
            if (c.secondaryText && !c.secondaryText->isEmpty())
                obj.insert(QStringLiteral("secondaryText"), *c.secondaryText);
            arr.append(obj);
        }
        inspectionTime = working.timeline.subtitleCues.isEmpty()
                             ? playhead
                             : working.timeline.subtitleCues.first().timing.startTime;
        notes.push_back(QStringLiteral("读取 %1 条字幕").arg(arr.size()));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("cues"), arr}};
    }
    if (type == QLatin1String("subtitles_update_text")) {
        QJsonArray updates;
        if (action.value(QStringLiteral("updates")).isArray()) {
            updates = action.value(QStringLiteral("updates")).toArray();
        } else if (action.contains(QStringLiteral("id"))) {
            updates.append(action);
        }
        int updatedCount = 0;
        for (const auto &uVal : updates) {
            const auto u = uVal.toObject();
            const QString id = u.value(QStringLiteral("id")).toString().trimmed();
            if (id.isEmpty())
                continue;
            for (auto &c : working.timeline.subtitleCues) {
                if (c.id == id) {
                    if (u.contains(QStringLiteral("text")))
                        c.text = u.value(QStringLiteral("text")).toString();
                    if (u.contains(QStringLiteral("secondaryText"))) {
                        const QString sec = u.value(QStringLiteral("secondaryText")).toString().trimmed();
                        if (sec.isEmpty())
                            c.secondaryText.reset();
                        else
                            c.secondaryText = sec;
                    }
                    c.manuallyEdited = true;
                    ++updatedCount;
                    inspectionTime = c.timing.startTime;
                    appendInkRange(inkRanges, c.timing.startTime, c.timing.endTime(),
                                   QStringLiteral("subtitle"), QStringLiteral("caption"),
                                   QStringLiteral("校对字幕"));
                    break;
                }
            }
        }
        notes.push_back(QStringLiteral("更新 %1 条字幕文案").arg(updatedCount));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), updatedCount > 0},
                {QStringLiteral("updated"), updatedCount}};
    }
    if (type == QLatin1String("subtitles_set")) {
        QVector<SubtitleCue> incoming;
        for (const auto &v : action.value(QStringLiteral("cues")).toArray()) {
            const auto obj = v.toObject();
            SubtitleCue cue;
            const QString id = obj.value(QStringLiteral("id")).toString().trimmed();
            if (!id.isEmpty())
                cue.id = id;
            const double st = std::max(0.0, obj.value(QStringLiteral("startTime")).toDouble(0.0));
            const double d = std::max(0.15, obj.value(QStringLiteral("duration")).toDouble(2.0));
            cue.timing = OverlayTiming{st, d};
            cue.text = obj.value(QStringLiteral("text")).toString();
            const QString sec = obj.value(QStringLiteral("secondaryText")).toString().trimmed();
            if (!sec.isEmpty())
                cue.secondaryText = sec;
            cue.manuallyEdited = obj.value(QStringLiteral("manuallyEdited")).toBool(false);
            incoming.push_back(cue);
        }
        const bool preserve = action.value(QStringLiteral("preserveManualEdits")).toBool(true);
        working.timeline.subtitleCues =
            preserve ? SpeechAnalysis::alignSubtitlesPreservingEdits(working.timeline.subtitleCues,
                                                                     incoming)
                     : incoming;
        if (!working.timeline.subtitleCues.isEmpty()) {
            const auto &first = working.timeline.subtitleCues.first();
            const auto &last = working.timeline.subtitleCues.last();
            inspectionTime = first.timing.startTime;
            appendInkRange(inkRanges, first.timing.startTime, last.timing.endTime(),
                           QStringLiteral("subtitle"), QStringLiteral("caption"),
                           QStringLiteral("对齐字幕"));
        }
        notes.push_back(QStringLiteral("写入 %1 条字幕").arg(working.timeline.subtitleCues.size()));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("count"), int(working.timeline.subtitleCues.size())}};
    }
    if (type == QLatin1String("speech_analyze")) {
        const double minPause =
            std::clamp(action.value(QStringLiteral("minPauseSeconds")).toDouble(0.45), 0.15, 10.0);
        const double noiseFloorDb =
            std::clamp(action.value(QStringLiteral("noiseFloorDb")).toDouble(-34.0), -70.0, -10.0);
        QVector<SpeechPauseCandidate> pauses;
        if (m_timeline) {
            const QVector<float> peaks = m_timeline->mergedWaveformPeaks();
            if (!peaks.isEmpty())
                pauses = SpeechAnalysis::analyzePausesFromPeaks(peaks, dur, minPause, noiseFloorDb);
        }
        const auto repeats = SpeechAnalysis::detectRepeatedTakes(working.timeline.subtitleCues);
        const auto asr =
            WindowsSpeechTranscriber::probeAvailability(m_owner ? m_owner->preferences() : nullptr);
        for (const auto &p : pauses) {
            appendInkRange(inkRanges, p.start, p.end, QStringLiteral("primary"),
                           QStringLiteral("inspect"), QStringLiteral("停顿候选"));
        }
        for (const auto &r : repeats) {
            appendInkRange(inkRanges, r.suggestedCutStart, r.suggestedCutEnd,
                           QStringLiteral("subtitle"), QStringLiteral("cut"), r.reason);
        }
        if (!pauses.isEmpty())
            inspectionTime = pauses.first().start;
        else if (!repeats.isEmpty())
            inspectionTime = repeats.first().suggestedCutStart;
        else
            inspectionTime = playhead;
        notes.push_back(QStringLiteral("语音分析完成（%1 处停顿，%2 处重录）")
                            .arg(pauses.size())
                            .arg(repeats.size()));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("pauses"), SpeechAnalysis::pausesToJson(pauses)},
                {QStringLiteral("repeats"), SpeechAnalysis::repeatsToJson(repeats)},
                {QStringLiteral("asrAvailability"), asr.toJson()}};
    }
    if (type == QLatin1String("template_read")) {
        const QString name = action.value(QStringLiteral("name")).toString().trimmed();
        const QString resolved = resolveAgentTemplatePath(name);
        if (resolved.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("模板名称不在白名单中或文件不存在")},
                    {QStringLiteral("allowedNames"), QJsonArray::fromStringList(allowedTemplateNames())}};
        }
        QFile f(resolved);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), f.errorString()}};
        }
        const QString content = QString::fromUtf8(f.readAll());
        notes.push_back(QStringLiteral("读取模板「%1」").arg(name));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("name"), name},
                {QStringLiteral("content"), content}};
    }
    if (type == QLatin1String("html_create")) {
        AnimationClip anim;
        double st = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead), 0.0,
                               std::max(dur - 0.2, 0.0));
        double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0), 0.4,
                              std::max(dur - st, 0.4));
        if (action.contains(QStringLiteral("speechAnchor"))) {
            double anchorStart = st;
            double anchorDur = d;
            if (resolveSpeechAnchorTiming(working.timeline.subtitleCues,
                                          action.value(QStringLiteral("speechAnchor")),
                                          anchorStart, anchorDur)) {
                st = std::clamp(anchorStart, 0.0, std::max(dur - 0.2, 0.0));
                d = std::clamp(anchorDur, 0.4, std::max(dur - st, 0.4));
            }
        }
        anim.timing = OverlayTiming{st, d};
        anim.templateKind = AnimationTemplate::customHtml;
        anim.title = action.value(QStringLiteral("title")).toString(QStringLiteral("HTML 动效"));
        anim.subtitle = action.value(QStringLiteral("subtitle")).toString();
        anim.htmlSource = action.value(QStringLiteral("htmlSource")).toString();
        if (anim.htmlSource.trimmed().isEmpty())
            anim.htmlSource = WebView2HtmlRenderer::defaultSampleHtml(anim.title, anim.subtitle);
        anim.position = {std::clamp(action.value(QStringLiteral("x")).toDouble(0.5), 0.05, 0.95),
                         std::clamp(action.value(QStringLiteral("y")).toDouble(0.5), 0.08, 0.92)};
        anim.width = std::clamp(action.value(QStringLiteral("width")).toDouble(0.48), 0.16, 0.95);
        working.timeline.animationClips.push_back(anim);
        inspectionTime = st;
        appendInkRange(inkRanges, st, st + d, QStringLiteral("overlay"), QStringLiteral("edit"),
                       QStringLiteral("创建 HTML 动效"));
        notes.push_back(QStringLiteral("创建 HTML 动效「%1」").arg(anim.title.left(18)));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("id"), anim.id},
                {QStringLiteral("startTime"), st},
                {QStringLiteral("duration"), d}};
    }
    if (type == QLatin1String("html_update")) {
        const QString id = action.value(QStringLiteral("id")).toString().trimmed();
        for (auto &anim : working.timeline.animationClips) {
            if (anim.id == id) {
                anim.templateKind = AnimationTemplate::customHtml;
                if (action.contains(QStringLiteral("htmlSource")))
                    anim.htmlSource = action.value(QStringLiteral("htmlSource")).toString();
                if (action.contains(QStringLiteral("title")))
                    anim.title = action.value(QStringLiteral("title")).toString();
                if (action.contains(QStringLiteral("subtitle")))
                    anim.subtitle = action.value(QStringLiteral("subtitle")).toString();
                if (action.contains(QStringLiteral("x")))
                    anim.position.x = std::clamp(action.value(QStringLiteral("x")).toDouble(anim.position.x), 0.05, 0.95);
                if (action.contains(QStringLiteral("y")))
                    anim.position.y = std::clamp(action.value(QStringLiteral("y")).toDouble(anim.position.y), 0.08, 0.92);
                if (action.contains(QStringLiteral("width")))
                    anim.width = std::clamp(action.value(QStringLiteral("width")).toDouble(anim.width), 0.16, 0.95);
                if (action.contains(QStringLiteral("startTime")))
                    anim.timing.startTime = std::clamp(action.value(QStringLiteral("startTime")).toDouble(anim.timing.startTime), 0.0, std::max(dur - 0.2, 0.0));
                if (action.contains(QStringLiteral("duration")))
                    anim.timing.duration = std::clamp(action.value(QStringLiteral("duration")).toDouble(anim.timing.duration), 0.4, std::max(dur - anim.timing.startTime, 0.4));
                if (action.contains(QStringLiteral("speechAnchor"))) {
                    double anchorStart = anim.timing.startTime;
                    double anchorDur = anim.timing.duration;
                    if (resolveSpeechAnchorTiming(working.timeline.subtitleCues,
                                                  action.value(QStringLiteral("speechAnchor")),
                                                  anchorStart, anchorDur)) {
                        anim.timing.startTime = std::clamp(anchorStart, 0.0, std::max(dur - 0.2, 0.0));
                        anim.timing.duration = std::clamp(anchorDur, 0.4, std::max(dur - anim.timing.startTime, 0.4));
                    }
                }
                WebView2HtmlRenderer::shared().clearCache();
                inspectionTime = anim.timing.startTime;
                appendInkRange(inkRanges, anim.timing.startTime, anim.timing.endTime(),
                               QStringLiteral("overlay"), QStringLiteral("edit"),
                               QStringLiteral("更新 HTML 动效"));
                notes.push_back(QStringLiteral("更新 HTML 动效「%1」").arg(anim.title.left(18)));
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), true},
                        {QStringLiteral("id"), anim.id},
                        {QStringLiteral("startTime"), anim.timing.startTime},
                        {QStringLiteral("duration"), anim.timing.duration}};
            }
        }
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("未找到指定 HTML 动效片段")}};
    }
    if (type == QLatin1String("canvas_snapshot")) {
        double snapTime = playhead;
        if (action.contains(QStringLiteral("time"))) {
            snapTime = std::clamp(action.value(QStringLiteral("time")).toDouble(playhead), 0.0, dur);
            seekTarget = snapTime;
            needsSeek = true;
        }
        if (m_packagePath.trimmed().isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("当前未打开有效项目包")}};
        }
        inspectionTime = snapTime;
        const QString snapPath =
            QDir(m_packagePath).filePath(QStringLiteral("recovery/agent-snapshot.png"));
        if (!QDir().mkpath(QFileInfo(snapPath).dir().absolutePath())) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("无法创建快照目录")}};
        }

        QImage frame(640, 360, QImage::Format_ARGB32_Premultiplied);
        frame.fill(QColor(0x0F, 0x17, 0x2A));
        QPainter p(&frame);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QColor(0xE2, 0xE8, 0xF0));
        p.drawText(QRect(24, 24, 592, 40), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("DogSC Canvas Snapshot  t=%1s  clips=%2")
                       .arg(snapTime, 0, 'f', 2)
                       .arg(working.timeline.animationClips.size() +
                            working.timeline.stickerClips.size()));
        p.end();
        QSaveFile snapOut(snapPath);
        snapOut.setDirectWriteFallback(false);
        if (!snapOut.open(QIODevice::WriteOnly) || !frame.save(&snapOut, "PNG") ||
            !snapOut.commit()) {
            snapOut.cancelWriting();
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("保存画布快照失败")}};
        }
        QJsonObject res{
            {QStringLiteral("type"), type},
            {QStringLiteral("ok"), true},
            {QStringLiteral("time"), snapTime},
            {QStringLiteral("path"), snapPath},
            {QStringLiteral("width"), frame.width()},
            {QStringLiteral("height"), frame.height()},
        };
        if (action.value(QStringLiteral("includeBase64")).toBool(false)) {
            QByteArray bytes;
            QBuffer buf(&bytes);
            buf.open(QIODevice::WriteOnly);
            frame.save(&buf, "PNG");
            res.insert(QStringLiteral("base64Png"), QString::fromLatin1(bytes.toBase64()));
        }
        notes.push_back(QStringLiteral("截取画布快照（%1s）").arg(snapTime, 0, 'f', 2));
        return res;
    }
    if (type == QLatin1String("markers_list")) {
        QJsonArray out;
        const TimelineMap map(std::max(dur, 0.001), working.timeline.sourceSequence.segments);
        for (const auto &m : working.recordingMarkers) {
            const double outStart = map.outputTime(m.sourceTime).value_or(m.sourceTime);
            QJsonObject item{
                {QStringLiteral("id"), m.id},
                {QStringLiteral("number"), m.number},
                {QStringLiteral("sourceTime"), m.sourceTime},
                {QStringLiteral("outputTime"), outStart},
                {QStringLiteral("duration"), m.duration},
                {QStringLiteral("isRange"), m.isRange()},
                {QStringLiteral("endTime"), outStart + (m.isRange() ? m.duration : 0.0)},
                {QStringLiteral("kind"), m.resolvedKind()},
                {QStringLiteral("label"), m.label},
            };
            out.append(item);
        }
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("count"), out.size()},
                {QStringLiteral("markers"), out}};
    }
    if (type == QLatin1String("markers_add")) {
        const double outStart =
            std::clamp(action.value(QStringLiteral("startTime")).toDouble(
                           action.value(QStringLiteral("time")).toDouble(playhead)),
                       0.0, dur);
        const double spanDur = std::max(0.0, action.value(QStringLiteral("duration")).toDouble(0.0));
        const QString label = action.value(QStringLiteral("label"))
                                  .toString(action.value(QStringLiteral("name")).toString())
                                  .trimmed();
        const QString kind = action.value(QStringLiteral("kind"))
                                 .toString(action.value(QStringLiteral("status")).toString())
                                 .trimmed();
        const TimelineMap map(std::max(dur, 0.001), working.timeline.sourceSequence.segments);
        const auto seg = map.segmentAt(outStart);
        qint64 maxNum = 0;
        for (const auto &m : working.recordingMarkers)
            maxNum = std::max(maxNum, m.number);
        RecordingMarker marker;
        marker.sourceTime = seg ? std::max(seg->sourceStart +
                                               (outStart - seg->outputStart) * seg->playbackRate,
                                           0.0)
                                : outStart;
        marker.sourceId = seg ? seg->resolvedSourceId() : QString{};
        marker.number = maxNum + 1;
        marker.label = label;
        if (spanDur > 1e-4)
            marker.duration = std::min(spanDur, std::max(0.0, dur - outStart));
        if (kind == QLatin1String("note") || kind == QLatin1String("done"))
            marker.kind = kind;
        working.recordingMarkers.push_back(marker);
        notes.push_back(QStringLiteral("添加时间线标记 #%1").arg(marker.number));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("id"), marker.id},
                {QStringLiteral("number"), marker.number},
                {QStringLiteral("outputTime"), outStart},
                {QStringLiteral("duration"), marker.duration},
                {QStringLiteral("kind"), marker.resolvedKind()},
                {QStringLiteral("label"), marker.label}};
    }
    if (type == QLatin1String("markers_update")) {
        const QString id = action.value(QStringLiteral("id")).toString();
        bool found = false;
        for (auto &m : working.recordingMarkers) {
            if (m.id != id)
                continue;
            if (action.contains(QStringLiteral("label")) || action.contains(QStringLiteral("name"))) {
                m.label = action.value(QStringLiteral("label"))
                              .toString(action.value(QStringLiteral("name")).toString())
                              .trimmed();
            }
            if (action.contains(QStringLiteral("duration"))) {
                const double d = action.value(QStringLiteral("duration")).toDouble(0.0);
                m.duration = (std::isfinite(d) && d > 1e-4) ? d : 0.0;
            }
            if (action.contains(QStringLiteral("startTime"))) {
                const double outStart =
                    std::clamp(action.value(QStringLiteral("startTime")).toDouble(0.0), 0.0, dur);
                const TimelineMap map(std::max(dur, 0.001), working.timeline.sourceSequence.segments);
                if (const auto seg = map.segmentAt(outStart)) {
                    m.sourceTime = std::max(
                        seg->sourceStart + (outStart - seg->outputStart) * seg->playbackRate, 0.0);
                    m.sourceId = seg->resolvedSourceId();
                } else {
                    m.sourceTime = outStart;
                }
            }
            if (action.contains(QStringLiteral("kind")) || action.contains(QStringLiteral("status"))) {
                const QString k = action.value(QStringLiteral("kind"))
                                      .toString(action.value(QStringLiteral("status")).toString())
                                      .trimmed();
                m.kind = (k == QLatin1String("note") || k == QLatin1String("done")) ? k : QString{};
            }
            found = true;
            break;
        }
        if (!found) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("未找到指定标记：%1").arg(id)}};
        }
        notes.push_back(QStringLiteral("更新标记"));
        return {{QStringLiteral("type"), type}, {QStringLiteral("ok"), true}, {QStringLiteral("id"), id}};
    }
    if (type == QLatin1String("markers_delete")) {
        const QString id = action.value(QStringLiteral("id")).toString();
        const bool clearAll = action.value(QStringLiteral("clearAll")).toBool(false);
        const int before = working.recordingMarkers.size();
        if (clearAll) {
            working.recordingMarkers.clear();
        } else {
            working.recordingMarkers.removeIf([&](const RecordingMarker &m) { return m.id == id; });
        }
        const int removed = before - working.recordingMarkers.size();
        if (removed == 0 && !clearAll) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("未找到指定标记：%1").arg(id)}};
        }
        notes.push_back(clearAll ? QStringLiteral("清除所有标记") : QStringLiteral("删除标记"));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("removed"), removed}};
    }
    if (type == QLatin1String("timeline_add_sticker")) {
        QString rawPath = action.value(QStringLiteral("path")).toString().trimmed();
        if (rawPath.isEmpty())
            rawPath = action.value(QStringLiteral("sourcePath")).toString().trimmed();
        if (rawPath.isEmpty())
            rawPath = action.value(QStringLiteral("relativePath")).toString().trimmed();
        if (rawPath.isEmpty()) {
            return {{QStringLiteral("type"), type},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("贴纸图片路径 path 不能为空")}};
        }
        QString relPath = rawPath;
        const QFileInfo fi(rawPath);
        if (fi.isAbsolute()) {
            if (!fi.exists() || !fi.isFile()) {
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("贴纸图片文件不存在")}};
            }
            if (m_packagePath.trimmed().isEmpty()) {
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("当前未打开有效项目包")}};
            }
            const QString relDir = QStringLiteral("media/imported");
            const QString absDir = QDir(m_packagePath).filePath(relDir);
            if (!QDir().mkpath(absDir)) {
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("无法创建项目导入目录")}};
            }
            const QString assetId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
            const QString safeBase = ProjectMediaExchange::sanitizedFilename(fi.completeBaseName());
            const QString suffix = fi.suffix().toLower();
            const QString dstName = safeBase + QLatin1Char('_') + assetId.left(6).toLower() +
                                    (suffix.isEmpty() ? QString{} : QLatin1Char('.') + suffix);
            const QString dstPath = QDir(absDir).filePath(dstName);
            const QString tempPath = QDir(absDir).filePath(
                QStringLiteral(".sticker-%1.tmp").arg(assetId.left(12).toLower()));
            if (!QFile::copy(rawPath, tempPath) ||
                !ProjectStore::replaceFileAtomically(tempPath, dstPath)) {
                QFile::remove(tempPath);
                return {{QStringLiteral("type"), type},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("复制贴纸图片失败")}};
            }
            relPath = relDir + QLatin1Char('/') + dstName;
            ProjectMediaAsset asset;
            asset.id = assetId;
            asset.name = action.value(QStringLiteral("name")).toString(fi.fileName()).trimmed();
            asset.relativePath = relPath;
            asset.kind = ProjectMediaAsset::Kind::image;
            working.timeline.mediaAssets.push_back(asset);
        }
        StickerClip st;
        const double start = std::clamp(action.value(QStringLiteral("startTime")).toDouble(playhead),
                                        0.0, std::max(dur - 0.1, 0.0));
        const double d = std::clamp(action.value(QStringLiteral("duration")).toDouble(3.0), 0.2,
                                    std::max(dur - start, 0.2));
        st.timing = OverlayTiming{start, d};
        st.relativePath = relPath;
        st.position = {std::clamp(action.value(QStringLiteral("x")).toDouble(0.5), 0.05, 0.95),
                       std::clamp(action.value(QStringLiteral("y")).toDouble(0.5), 0.05, 0.95)};
        st.width = std::clamp(action.value(QStringLiteral("width")).toDouble(0.32), 0.05, 1.0);
        st.opacity = std::clamp(action.value(QStringLiteral("opacity")).toDouble(1.0), 0.0, 1.0);
        st.rotationDegrees = action.value(QStringLiteral("rotationDegrees")).toDouble(0.0);
        st.cornerRadius = std::clamp(action.value(QStringLiteral("cornerRadius")).toDouble(18.0), 0.0, 120.0);
        working.timeline.stickerClips.push_back(st);
        inspectionTime = start;
        appendInkRange(inkRanges, start, start + d, QStringLiteral("overlay"),
                       QStringLiteral("edit"), QStringLiteral("添加贴纸"));
        notes.push_back(QStringLiteral("添加图片贴纸"));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), true},
                {QStringLiteral("id"), st.id},
                {QStringLiteral("relativePath"), relPath},
                {QStringLiteral("startTime"), start},
                {QStringLiteral("duration"), d}};
    }
    if (type == QLatin1String("timeline_update")) {
        QJsonArray changes;
        if (action.value(QStringLiteral("changes")).isArray()) {
            changes = action.value(QStringLiteral("changes")).toArray();
        } else if (action.contains(QStringLiteral("id"))) {
            changes.append(action);
        }
        auto patchMediaRotation = [](std::optional<MediaRotation> &slot, const QJsonObject &patch) {
            if (patch.contains(QStringLiteral("mediaRotation"))) {
                const QJsonValue v = patch.value(QStringLiteral("mediaRotation"));
                if (v.isNull()) {
                    slot.reset();
                } else if (v.isObject()) {
                    slot = MediaRotation::decodeOptional(v.toObject());
                }
            }
            if (patch.contains(QStringLiteral("quarterTurns")) ||
                patch.contains(QStringLiteral("levelDegrees")) ||
                patch.contains(QStringLiteral("adjustment"))) {
                MediaRotation mr = slot.value_or(MediaRotation{});
                int turns = mr.quarterTurns;
                double deg = mr.adjustment;
                if (patch.contains(QStringLiteral("quarterTurns")))
                    turns = patch.value(QStringLiteral("quarterTurns")).toInt(turns);
                if (patch.contains(QStringLiteral("levelDegrees")))
                    deg = patch.value(QStringLiteral("levelDegrees")).toDouble(deg);
                else if (patch.contains(QStringLiteral("adjustment")))
                    deg = patch.value(QStringLiteral("adjustment")).toDouble(deg);
                slot = MediaRotation(turns, deg).nonIdentity();
            }
        };
        int updatedCount = 0;
        QJsonArray notFound;
        for (const auto &cVal : changes) {
            const QJsonObject item = cVal.toObject();
            const QString id = item.value(QStringLiteral("id")).toString().trimmed();
            const QJsonObject patch = item.value(QStringLiteral("patch")).isObject()
                                          ? item.value(QStringLiteral("patch")).toObject()
                                          : item;
            if (id.isEmpty())
                continue;
            bool matched = false;
            if (working.timeline.sourceSequence.segments) {
                for (auto &seg : *working.timeline.sourceSequence.segments) {
                    if (seg.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("playbackRate")))
                        seg.playbackRate = std::clamp(patch.value(QStringLiteral("playbackRate")).toDouble(seg.playbackRate), 0.25, 16.0);
                    patchMediaRotation(seg.mediaRotation, patch);
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &z : working.timeline.zoomClips) {
                    if (z.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        z.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(z.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("endTime")))
                        z.endTime = std::clamp(patch.value(QStringLiteral("endTime")).toDouble(z.endTime), z.startTime + 0.1, dur);
                    else if (patch.contains(QStringLiteral("duration")))
                        z.endTime = std::clamp(z.startTime + patch.value(QStringLiteral("duration")).toDouble(z.duration()), z.startTime + 0.1, dur);
                    if (patch.contains(QStringLiteral("scale")))
                        z.scale = std::clamp(patch.value(QStringLiteral("scale")).toDouble(z.scale), 1.0, 5.0);
                    if (patch.contains(QStringLiteral("x")))
                        z.focus.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(z.focus.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        z.focus.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(z.focus.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("enterDuration")))
                        z.enterDuration = std::clamp(patch.value(QStringLiteral("enterDuration")).toDouble(z.enterDuration), 0.0, 5.0);
                    if (patch.contains(QStringLiteral("exitDuration")))
                        z.exitDuration = std::clamp(patch.value(QStringLiteral("exitDuration")).toDouble(z.exitDuration), 0.0, 5.0);
                    inspectionTime = z.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &sm : working.timeline.screenMotionClips) {
                    if (sm.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        sm.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(sm.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        sm.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(sm.timing.duration), 0.1, std::max(dur - sm.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("x")))
                        sm.target.position.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(sm.target.position.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        sm.target.position.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(sm.target.position.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("scale")))
                        sm.target.scale = std::clamp(patch.value(QStringLiteral("scale")).toDouble(sm.target.scale), 0.25, 4.0);
                    if (patch.contains(QStringLiteral("rotationX")))
                        sm.target.rotationX = std::clamp(patch.value(QStringLiteral("rotationX")).toDouble(sm.target.rotationX), -45.0, 45.0);
                    if (patch.contains(QStringLiteral("rotationY")))
                        sm.target.rotationY = std::clamp(patch.value(QStringLiteral("rotationY")).toDouble(sm.target.rotationY), -45.0, 45.0);
                    if (patch.contains(QStringLiteral("rotationZ")))
                        sm.target.rotationZ = std::clamp(patch.value(QStringLiteral("rotationZ")).toDouble(sm.target.rotationZ), -180.0, 180.0);
                    inspectionTime = sm.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &cm : working.timeline.cameraMotionClips) {
                    if (cm.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        cm.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(cm.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        cm.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(cm.timing.duration), 0.1, std::max(dur - cm.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("x")))
                        cm.target.position.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(cm.target.position.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        cm.target.position.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(cm.target.position.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("size")))
                        cm.target.size = std::clamp(patch.value(QStringLiteral("size")).toDouble(cm.target.size), 0.1, 1.0);
                    if (patch.contains(QStringLiteral("opacity")))
                        cm.target.opacity = std::clamp(patch.value(QStringLiteral("opacity")).toDouble(cm.target.opacity), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("fullscreen")))
                        cm.target.layout.fullscreen = patch.value(QStringLiteral("fullscreen")).toBool(cm.target.layout.fullscreen);
                    inspectionTime = cm.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &mc : working.timeline.mosaicClips) {
                    if (mc.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        mc.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(mc.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        mc.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(mc.timing.duration), 0.1, std::max(dur - mc.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("x")))
                        mc.sourceRect.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(mc.sourceRect.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        mc.sourceRect.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(mc.sourceRect.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("width")))
                        mc.sourceRect.width = std::clamp(patch.value(QStringLiteral("width")).toDouble(mc.sourceRect.width), 0.02, 1.0);
                    if (patch.contains(QStringLiteral("height")))
                        mc.sourceRect.height = std::clamp(patch.value(QStringLiteral("height")).toDouble(mc.sourceRect.height), 0.02, 1.0);
                    if (patch.contains(QStringLiteral("intensity")))
                        mc.intensity = std::clamp(patch.value(QStringLiteral("intensity")).toDouble(mc.intensity), 0.0, 1.0);
                    mc.sourceRect = mc.sourceRect.clamped();
                    inspectionTime = mc.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &st : working.timeline.stickerClips) {
                    if (st.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        st.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(st.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        st.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(st.timing.duration), 0.1, std::max(dur - st.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("x")))
                        st.position.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(st.position.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        st.position.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(st.position.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("width")))
                        st.width = std::clamp(patch.value(QStringLiteral("width")).toDouble(st.width), 0.04, 1.0);
                    if (patch.contains(QStringLiteral("opacity")))
                        st.opacity = std::clamp(patch.value(QStringLiteral("opacity")).toDouble(st.opacity), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("rotationDegrees")))
                        st.rotationDegrees = patch.value(QStringLiteral("rotationDegrees")).toDouble(st.rotationDegrees);
                    if (patch.contains(QStringLiteral("cornerRadius")))
                        st.cornerRadius = std::clamp(patch.value(QStringLiteral("cornerRadius")).toDouble(st.cornerRadius), 0.0, 120.0);
                    if (patch.contains(QStringLiteral("layerIndex")))
                        st.layerIndex = patch.value(QStringLiteral("layerIndex")).toInteger(st.layerIndex);
                    if (patch.contains(QStringLiteral("aboveCamera")))
                        st.aboveCamera = patch.value(QStringLiteral("aboveCamera")).toBool(st.aboveCamera);
                    if (st.titleSpec) {
                        if (patch.contains(QStringLiteral("text")))
                            st.titleSpec->text = patch.value(QStringLiteral("text")).toString();
                        if (patch.contains(QStringLiteral("subtitle")))
                            st.titleSpec->subtitle = patch.value(QStringLiteral("subtitle")).toString();
                    }
                    inspectionTime = st.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &a : working.timeline.animationClips) {
                    if (a.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        a.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(a.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        a.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(a.timing.duration), 0.2, std::max(dur - a.timing.startTime, 0.2));
                    if (patch.contains(QStringLiteral("x")))
                        a.position.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(a.position.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        a.position.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(a.position.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("width")))
                        a.width = std::clamp(patch.value(QStringLiteral("width")).toDouble(a.width), 0.1, 1.0);
                    if (patch.contains(QStringLiteral("title")))
                        a.title = patch.value(QStringLiteral("title")).toString();
                    if (patch.contains(QStringLiteral("subtitle")))
                        a.subtitle = patch.value(QStringLiteral("subtitle")).toString();
                    if (patch.contains(QStringLiteral("htmlSource")))
                        a.htmlSource = patch.value(QStringLiteral("htmlSource")).toString();
                    inspectionTime = a.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &vc : working.timeline.videoClips) {
                    if (vc.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        vc.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(vc.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        vc.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(vc.timing.duration), 0.1, std::max(dur - vc.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("sourceStart")))
                        vc.sourceStart = std::max(0.0, patch.value(QStringLiteral("sourceStart")).toDouble(vc.sourceStart));
                    if (patch.contains(QStringLiteral("playbackRate")))
                        vc.playbackRate = std::clamp(patch.value(QStringLiteral("playbackRate")).toDouble(vc.playbackRate), 0.25, 8.0);
                    if (patch.contains(QStringLiteral("volume")))
                        vc.volume = std::clamp(patch.value(QStringLiteral("volume")).toDouble(vc.volume), 0.0, 2.0);
                    if (patch.contains(QStringLiteral("isMuted")))
                        vc.isMuted = patch.value(QStringLiteral("isMuted")).toBool(vc.isMuted);
                    if (patch.contains(QStringLiteral("x")))
                        vc.position.x = std::clamp(patch.value(QStringLiteral("x")).toDouble(vc.position.x), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("y")))
                        vc.position.y = std::clamp(patch.value(QStringLiteral("y")).toDouble(vc.position.y), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("width")))
                        vc.width = std::clamp(patch.value(QStringLiteral("width")).toDouble(vc.width), 0.08, 1.0);
                    if (patch.contains(QStringLiteral("opacity")))
                        vc.opacity = std::clamp(patch.value(QStringLiteral("opacity")).toDouble(vc.opacity), 0.0, 1.0);
                    if (patch.contains(QStringLiteral("cornerRadius")))
                        vc.cornerRadius = std::clamp(patch.value(QStringLiteral("cornerRadius")).toDouble(vc.cornerRadius), 0.0, 120.0);
                    if (patch.contains(QStringLiteral("rotationDegrees")))
                        vc.rotationDegrees = patch.value(QStringLiteral("rotationDegrees")).toDouble(vc.rotationDegrees);
                    patchMediaRotation(vc.mediaRotation, patch);
                    inspectionTime = vc.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &ac : working.timeline.audioClips) {
                    if (ac.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        ac.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(ac.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        ac.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(ac.timing.duration), 0.1, std::max(dur - ac.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("sourceStart")))
                        ac.sourceStart = std::max(0.0, patch.value(QStringLiteral("sourceStart")).toDouble(ac.sourceStart));
                    if (patch.contains(QStringLiteral("playbackRate")))
                        ac.playbackRate = std::clamp(patch.value(QStringLiteral("playbackRate")).toDouble(ac.playbackRate), 0.25, 8.0);
                    if (patch.contains(QStringLiteral("volume")))
                        ac.volume = std::clamp(patch.value(QStringLiteral("volume")).toDouble(ac.volume), 0.0, 2.0);
                    if (patch.contains(QStringLiteral("isMuted")))
                        ac.isMuted = patch.value(QStringLiteral("isMuted")).toBool(ac.isMuted);
                    if (patch.contains(QStringLiteral("fadeIn")))
                        ac.fadeIn = std::clamp(patch.value(QStringLiteral("fadeIn")).toDouble(ac.fadeIn), 0.0, 30.0);
                    if (patch.contains(QStringLiteral("fadeOut")))
                        ac.fadeOut = std::clamp(patch.value(QStringLiteral("fadeOut")).toDouble(ac.fadeOut), 0.0, 30.0);
                    if (patch.contains(QStringLiteral("ducksUnderSpeech")))
                        ac.ducksUnderSpeech = patch.value(QStringLiteral("ducksUnderSpeech")).toBool(ac.ducksUnderSpeech);
                    if (patch.contains(QStringLiteral("name")))
                        ac.name = patch.value(QStringLiteral("name")).toString();
                    if (patch.contains(QStringLiteral("role")))
                        ac.role = patch.value(QStringLiteral("role")).toString();
                    inspectionTime = ac.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                for (auto &sub : working.timeline.subtitleCues) {
                    if (sub.id != id)
                        continue;
                    if (patch.contains(QStringLiteral("startTime")))
                        sub.timing.startTime = std::clamp(patch.value(QStringLiteral("startTime")).toDouble(sub.timing.startTime), 0.0, dur);
                    if (patch.contains(QStringLiteral("duration")))
                        sub.timing.duration = std::clamp(patch.value(QStringLiteral("duration")).toDouble(sub.timing.duration), 0.1, std::max(dur - sub.timing.startTime, 0.1));
                    if (patch.contains(QStringLiteral("text"))) {
                        sub.text = patch.value(QStringLiteral("text")).toString();
                        sub.manuallyEdited = true;
                    }
                    if (patch.contains(QStringLiteral("secondaryText"))) {
                        const QString sec = patch.value(QStringLiteral("secondaryText")).toString().trimmed();
                        if (sec.isEmpty())
                            sub.secondaryText.reset();
                        else
                            sub.secondaryText = sec;
                        sub.manuallyEdited = true;
                    }
                    inspectionTime = sub.timing.startTime;
                    matched = true;
                    break;
                }
            }
            if (matched)
                ++updatedCount;
            else
                notFound.append(id);
        }
        notes.push_back(QStringLiteral("批量更新 %1 个时间线片段").arg(updatedCount));
        return {{QStringLiteral("type"), type},
                {QStringLiteral("ok"), updatedCount > 0},
                {QStringLiteral("updated"), updatedCount},
                {QStringLiteral("notFound"), notFound}};
    }
    return {{QStringLiteral("type"), type},
            {QStringLiteral("ok"), false},
            {QStringLiteral("error"), QStringLiteral("不支持的操作类型：%1").arg(type)}};
}

QJsonObject EditorAgentBridge::executeActions(const QJsonArray &actions, const QString &undoLabel) {
    if (!m_store)
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("当前没有打开的项目")}};
    if (actions.isEmpty())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("操作列表为空")}};

    // Handle direct undo/redo immediately.
    if (actions.size() == 1) {
        const QString t = actions.first().toObject().value(QStringLiteral("type")).toString();
        if (t == QLatin1String("undo")) {
            const bool done = m_store->undo();
            emit activityLogged(done ? QStringLiteral("撤销上一步") : QStringLiteral("没有可撤销的历史"));
            return {{QStringLiteral("ok"), done}, {QStringLiteral("summary"), QStringLiteral("已撤销")}};
        }
        if (t == QLatin1String("redo")) {
            const bool done = m_store->redo();
            emit activityLogged(done ? QStringLiteral("重做上一步") : QStringLiteral("没有可重做的历史"));
            return {{QStringLiteral("ok"), done}, {QStringLiteral("summary"), QStringLiteral("已重做")}};
        }
    }

    RecorderProject working = m_store->project();
    QJsonArray results;
    QStringList notes;
    QVariantList inkRanges;
    bool needsSeek = false;
    double seekTarget = 0.0;
    double inspectionTime = m_playback ? m_playback->outputTime() : 0.0;
    bool anyOk = false;

    try {
        for (const auto &v : actions) {
            if (!v.isObject())
                continue;
            const QJsonObject res = applySingleAction(v.toObject(), working, notes, needsSeek,
                                                      seekTarget, inkRanges, inspectionTime);
            results.append(res);
            if (res.value(QStringLiteral("ok")).toBool())
                anyOk = true;
        }
        if (working != m_store->project()) {
            if (const auto cmd = ProjectCommand::replacing(m_store->project(), working))
                m_store->perform(*cmd, undoLabel);
        }
        if (needsSeek && m_playback)
            m_playback->seek(seekTarget, true);
    } catch (const std::exception &e) {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QString::fromUtf8(e.what())},
                {QStringLiteral("results"), results}};
    }

    const QString summary = notes.join(QStringLiteral("；"));
    if (anyOk && m_timeline) {
        m_timeline->showAgentTimelineFeedback(
            inspectionTime, summary.isEmpty() ? undoLabel : summary, inkRanges);
    }
    if (!summary.isEmpty())
        emit activityLogged(summary);
    return {
        {QStringLiteral("ok"), anyOk},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("results"), results},
    };
}

} // namespace dogsc
