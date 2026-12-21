// Localhost-only HTTP JSON bridge implementation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorAgentBridge.h"
#include "EditorWindowController.h"
#include "core/ProjectEditing.h"
#include "core/SubtitleSrt.h"
#include "editor/ProjectCommand.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QUuid>
#include <algorithm>
#include <cmath>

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

} // namespace

EditorAgentBridge::EditorAgentBridge(EditorWindowController *owner, QObject *parent)
    : QObject(parent), m_owner(owner),
      m_token(QUuid::createUuid().toString(QUuid::Id128).toLower()) {}

EditorAgentBridge::~EditorAgentBridge() {
    stop();
}

void EditorAgentBridge::bind(EditorStore *store, EditorMediaSession *media,
                             EditorPlaybackController *playback,
                             EditorTimelineController *timeline, const QString &packagePath) {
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
    m_store = nullptr;
    m_media = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    stop();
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
    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(doc).toJson(QJsonDocument::Indented));
}

void EditorAgentBridge::removeDiscoveryFile() {
    const QString path = discoveryFilePath();
    QFile f(path);
    if (!f.exists())
        return;
    if (f.open(QIODevice::ReadOnly)) {
        const auto parsed = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        if (parsed.value(QStringLiteral("token")).toString() == m_token)
            QFile::remove(path);
    }
}

void EditorAgentBridge::handleIncomingConnection() {
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket *socket = m_server->nextPendingConnection();
        auto buffer = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer]() {
            constexpr qsizetype kMaxRequestBytes = 16 * 1024 * 1024;
            constexpr qsizetype kMaxHeaderBytes = 64 * 1024;
            buffer->append(socket->readAll());
            const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
            if (headerEnd < 0) {
                if (buffer->size() > kMaxHeaderBytes) {
                    buffer->clear();
                    writeJsonResponse(
                        socket, 431, QStringLiteral("Request Header Fields Too Large"),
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
                        buffer->clear();
                        writeJsonResponse(
                            socket, 400, QStringLiteral("Bad Request"),
                            {{QStringLiteral("error"), QStringLiteral("无效的 Content-Length")}});
                        return;
                    }
                    if (parsed > kMaxRequestBytes) {
                        buffer->clear();
                        writeJsonResponse(
                            socket, 413, QStringLiteral("Payload Too Large"),
                            {{QStringLiteral("error"), QStringLiteral("请求体超过 16 MiB 限制")}});
                        return;
                    }
                    contentLength = qsizetype(parsed);
                }
            }
            if (buffer->size() > headerEnd + 4 + kMaxRequestBytes) {
                buffer->clear();
                writeJsonResponse(
                    socket, 413, QStringLiteral("Payload Too Large"),
                    {{QStringLiteral("error"), QStringLiteral("请求体超过 16 MiB 限制")}});
                return;
            }
            if (buffer->size() < headerEnd + 4 + contentLength)
                return;
            const QByteArray fullReq = *buffer;
            buffer->clear();
            processHttpRequest(socket, fullReq);
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
}

void EditorAgentBridge::writeJsonResponse(QTcpSocket *socket, int statusCode,
                                          const QString &statusText, const QJsonObject &body) {
    if (!socket)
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

    if (!m_store) {
        writeJsonResponse(socket, 409, QStringLiteral("Conflict"),
                          {{QStringLiteral("error"), QStringLiteral("No project is currently open")}});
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

QJsonObject EditorAgentBridge::projectSummaryJson() const {
    if (!m_store)
        return {{QStringLiteral("open"), false}};
    const auto &p = m_store->project();
    const auto &tl = p.timeline;
    return {
        {QStringLiteral("open"), true},
        {QStringLiteral("revision"), qint64(m_store->revision())},
        {QStringLiteral("title"), p.title},
        {QStringLiteral("packagePath"), m_packagePath},
        {QStringLiteral("duration"), m_timeline ? m_timeline->duration() : 0.0},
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
         }},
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
    QJsonArray zooms, subs, anims;
    for (const auto &z : tl.zoomClips) {
        zooms.append(QJsonObject{{QStringLiteral("id"), z.id},
                                 {QStringLiteral("startTime"), z.startTime},
                                 {QStringLiteral("endTime"), z.endTime},
                                 {QStringLiteral("scale"), z.scale}});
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
                                 {QStringLiteral("subtitle"), a.subtitle}});
    }
    return {
        {QStringLiteral("revision"), qint64(m_store->revision())},
        {QStringLiteral("duration"), m_timeline ? m_timeline->duration() : 0.0},
        {QStringLiteral("playhead"), m_playback ? m_playback->outputTime() : 0.0},
        {QStringLiteral("segments"), segs},
        {QStringLiteral("zoomClips"), zooms},
        {QStringLiteral("subtitleCues"), subs},
        {QStringLiteral("animationClips"), anims},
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
                                                 bool &needsSeek, double &seekTarget) {
    const QString type = action.value(QStringLiteral("type")).toString();
    const double dur = m_timeline ? std::max(m_timeline->duration(), 1.0) : 10.0;
    const double fullSrc = m_timeline ? m_timeline->fullSourceDuration() : dur;
    const double playhead = m_playback ? m_playback->outputTime() : 0.0;

    if (type == QLatin1String("seek")) {
        seekTarget = std::clamp(action.value(QStringLiteral("time")).toDouble(0.0), 0.0, dur);
        needsSeek = true;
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
    bool needsSeek = false;
    double seekTarget = 0.0;
    bool anyOk = false;

    try {
        for (const auto &v : actions) {
            if (!v.isObject())
                continue;
            const QJsonObject res = applySingleAction(v.toObject(), working, notes, needsSeek, seekTarget);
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
    if (!summary.isEmpty())
        emit activityLogged(summary);
    return {
        {QStringLiteral("ok"), anyOk},
        {QStringLiteral("summary"), summary},
        {QStringLiteral("results"), results},
    };
}

} // namespace dogsc
