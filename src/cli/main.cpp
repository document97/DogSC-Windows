// Standalone CLI & stdio JSON-RPC 2.0 MCP Server for DogSC's local HTTP Agent Bridge.
// Enables Claude Code, Codex CLI, Antigravity, and terminal scripts to inspect and edit
// the open DogSC project with full Undo/Redo support.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <iostream>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

struct BridgeEndpoint {
    QString host = QStringLiteral("127.0.0.1");
    quint16 port = 0;
    QString token;
    QString error;
};

BridgeEndpoint resolveBridge() {
    BridgeEndpoint ep;
    const QString envUrl = qEnvironmentVariable("DOGSC_BRIDGE_URL").trimmed();
    const QString envTok = qEnvironmentVariable("DOGSC_BRIDGE_TOKEN").trimmed();
    if (!envUrl.isEmpty() && !envTok.isEmpty()) {
        const QUrl u(envUrl);
        if (u.isValid() && u.port() > 0) {
            ep.host = u.host().isEmpty() ? QStringLiteral("127.0.0.1") : u.host();
            ep.port = quint16(u.port());
            ep.token = envTok;
            return ep;
        }
    }
    const QString envFile = qEnvironmentVariable("DOGSC_BRIDGE_FILE").trimmed();
    const QString path = envFile.isEmpty()
                             ? QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
                                   .filePath(QStringLiteral(".dogsc/bridge.json"))
                             : envFile;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        ep.error = QStringLiteral("找不到 DogSC Agent Bridge 连接文件：%1（请确认 DogSC 编辑器已打开项目且启用了 Agent Bridge）").arg(path);
        return ep;
    }
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    ep.port = quint16(obj.value(QStringLiteral("port")).toInt());
    ep.token = obj.value(QStringLiteral("token")).toString();
    QString rawUrl = obj.value(QStringLiteral("url")).toString();
    if (rawUrl.isEmpty())
        rawUrl = obj.value(QStringLiteral("endpoint")).toString();
    const QUrl u(rawUrl);
    if (u.isValid() && !u.host().isEmpty())
        ep.host = u.host();
    if (ep.port == 0 || ep.token.isEmpty()) {
        ep.error = QStringLiteral("bridge.json 内容无效：%1").arg(path);
    }
    return ep;
}

struct HttpResult {
    int statusCode = 0;
    QByteArray body;
    QString error;
};

HttpResult requestBridge(const BridgeEndpoint &ep, const QByteArray &method,
                         const QByteArray &path, const QByteArray &body = {}) {
    HttpResult res;
    if (!ep.error.isEmpty()) {
        res.error = ep.error;
        return res;
    }
    QTcpSocket sock;
    sock.connectToHost(ep.host, ep.port);
    if (!sock.waitForConnected(3000)) {
        res.error = QStringLiteral("无法连接 DogSC Agent Bridge (%1:%2): %3")
                        .arg(ep.host)
                        .arg(ep.port)
                        .arg(sock.errorString());
        return res;
    }
    QByteArray req = method + " " + path + " HTTP/1.1\r\n"
                     "Host: " + ep.host.toUtf8() + ":" + QByteArray::number(ep.port) + "\r\n"
                     "Authorization: Bearer " + ep.token.toUtf8() + "\r\n"
                     "Connection: close\r\n";
    if (!body.isEmpty()) {
        req += "Content-Type: application/json\r\n"
               "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    }
    req += "\r\n";
    req += body;
    sock.write(req);
    while (sock.bytesToWrite() > 0) {
        if (!sock.waitForBytesWritten(10000)) {
            res.error = QStringLiteral("向 DogSC Agent Bridge 发送请求超时或失败：%1")
                            .arg(sock.errorString());
            return res;
        }
    }

    constexpr qint64 kOverallTimeoutMs = 120000;
    QElapsedTimer timer;
    timer.start();
    QByteArray raw;
    qsizetype sep = -1;
    qint64 contentLength = -1;
    bool headersParsed = false;

    auto parseHeadersIfReady = [&] {
        if (headersParsed)
            return;
        sep = raw.indexOf("\r\n\r\n");
        if (sep < 0)
            return;
        headersParsed = true;
        const QByteArray headerBlock = raw.left(sep);
        const QList<QByteArray> lines = headerBlock.split('\n');
        if (!lines.isEmpty()) {
            const QList<QByteArray> parts = lines.first().trimmed().split(' ');
            if (parts.size() >= 2)
                res.statusCode = parts[1].toInt();
        }
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines[i].trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == "content-length") {
                bool okLen = false;
                const qint64 parsed = line.mid(colon + 1).trimmed().toLongLong(&okLen);
                if (okLen && parsed >= 0)
                    contentLength = parsed;
            }
        }
    };

    while (true) {
        raw.append(sock.readAll());
        parseHeadersIfReady();
        if (headersParsed && contentLength >= 0 && raw.size() >= sep + 4 + contentLength)
            break;
        if (sock.state() == QAbstractSocket::UnconnectedState)
            break;
        const qint64 remainingMs = kOverallTimeoutMs - timer.elapsed();
        if (remainingMs <= 0) {
            res.error = QStringLiteral("等待 DogSC Agent Bridge 响应超时（120s）");
            return res;
        }
        const int waitChunk = int(std::min<qint64>(5000, remainingMs));
        if (!sock.waitForReadyRead(waitChunk)) {
            raw.append(sock.readAll());
            parseHeadersIfReady();
            if (sock.state() == QAbstractSocket::UnconnectedState)
                break;
            if (sock.error() != QAbstractSocket::SocketTimeoutError) {
                if (headersParsed)
                    break;
                res.error = QStringLiteral("读取 DogSC Agent Bridge 响应失败：%1")
                                .arg(sock.errorString());
                return res;
            }
        }
    }
    raw.append(sock.readAll());
    parseHeadersIfReady();

    if (sep < 0) {
        res.error = QStringLiteral("Bridge 返回了不完整的 HTTP 响应");
        return res;
    }
    res.body = (contentLength >= 0) ? raw.mid(sep + 4, qsizetype(contentLength)) : raw.mid(sep + 4);
    return res;
}

BridgeEndpoint ensureDogscRunning(int timeoutMs = 15000) {
    BridgeEndpoint ep = resolveBridge();
    if (ep.error.isEmpty()) {
        const HttpResult ping = requestBridge(ep, "GET", "/health");
        if (ping.error.isEmpty() && ping.statusCode >= 200 && ping.statusCode < 300)
            return ep;
    }
    const QString exeDir = QCoreApplication::applicationDirPath();
    QString dogscExe = QDir(exeDir).filePath(QStringLiteral("dogsc.exe"));
    if (!QFileInfo::exists(dogscExe))
        dogscExe = QDir(exeDir).filePath(QStringLiteral("dogsc"));
    if (!QFileInfo::exists(dogscExe)) {
        ep.error = QStringLiteral("未找到同目录下的 DogSC 主程序：%1").arg(dogscExe);
        return ep;
    }
    if (!QProcess::startDetached(dogscExe, {}, exeDir)) {
        ep.error = QStringLiteral("无法启动 DogSC 主程序：%1").arg(dogscExe);
        return ep;
    }
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QThread::msleep(250);
        ep = resolveBridge();
        if (ep.error.isEmpty()) {
            const HttpResult ping = requestBridge(ep, "GET", "/health");
            if (ping.error.isEmpty() && ping.statusCode >= 200 && ping.statusCode < 300)
                return ep;
        }
    }
    ep.error = QStringLiteral("已启动 DogSC，但在 %1 秒内未检测到 Agent Bridge 就绪")
                   .arg(timeoutMs / 1000);
    return ep;
}

void writeMcpResponse(const QJsonObject &obj, bool useContentLength) {
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (useContentLength) {
        std::cout << "Content-Length: " << payload.size() << "\r\n\r\n"
                  << payload.constData() << std::flush;
    } else {
        std::cout << payload.constData() << "\n" << std::flush;
    }
}

QJsonObject mcpToolsList() {
    auto makeTool = [](const char *name, const char *desc, const QJsonObject &props,
                       const QJsonArray &req = {}) {
        QJsonObject schema{{"type", "object"}, {"properties", props}};
        if (!req.isEmpty())
            schema["required"] = req;
        return QJsonObject{{"name", name}, {"description", desc}, {"inputSchema", schema}};
    };

    QJsonArray tools;
    tools.append(makeTool("dogsc_get_project",
                          "Inspect the currently open DogSC project summary (title, duration, playhead, canvas style, track counts).",
                          {}));
    tools.append(makeTool("dogsc_get_timeline",
                          "Read the full timeline snapshot of the open DogSC project (segments, zooms, subtitles, animations).",
                          {}));
    tools.append(makeTool("dogsc_apply_actions",
                          "Apply one or more atomic undoable editing actions to the open DogSC project.",
                          {{"actions", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}},
                           {"undoLabel", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"actions"}));
    tools.append(makeTool("media_list",
                          "List project recording sources, imported media assets, media folders, and bundled built-in soundtracks.",
                          {}));
    tools.append(makeTool("media_import",
                          "Import a local image, audio, or video file into the project media library.",
                          {{"path", QJsonObject{{"type", "string"}}},
                           {"folderId", QJsonObject{{"type", "string"}}},
                           {"name", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"path"}));
    tools.append(makeTool("image_download",
                          "Download a remote http/https image into the project media library (and optionally place as a sticker).",
                          {{"url", QJsonObject{{"type", "string"}}},
                           {"name", QJsonObject{{"type", "string"}}},
                           {"placeOnTimeline", QJsonObject{{"type", "boolean"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}}},
                          QJsonArray{"url"}));
    tools.append(makeTool("sound_download",
                          "Download a remote http/https audio file into the project media library (and optionally place on the audio track).",
                          {{"url", QJsonObject{{"type", "string"}}},
                           {"name", QJsonObject{{"type", "string"}}},
                           {"placeOnTimeline", QJsonObject{{"type", "boolean"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"role", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"url"}));
    tools.append(makeTool("sound_synth",
                          "Synthesize a procedural 48kHz PCM WAV SFX (whoosh, pop, chime, click, tick, shutter, riser, success, alert, softThud) and optionally place it on the timeline.",
                          {{"preset", QJsonObject{{"type", "string"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"pitchHz", QJsonObject{{"type", "number"}}},
                           {"gain", QJsonObject{{"type", "number"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"addToTimeline", QJsonObject{{"type", "boolean"}}}},
                          QJsonArray{"preset"}));
    tools.append(makeTool("timeline_add_audio",
                          "Insert an audio clip onto the timeline audio track.",
                          {{"sourcePath", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"sourceStart", QJsonObject{{"type", "number"}}},
                           {"volume", QJsonObject{{"type", "number"}}},
                           {"role", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"sourcePath"}));
    tools.append(makeTool("timeline_add_video",
                          "Insert a B-roll / picture-in-picture video clip onto the timeline overlay track.",
                          {{"sourcePath", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"sourceStart", QJsonObject{{"type", "number"}}},
                           {"volume", QJsonObject{{"type", "number"}}},
                           {"x", QJsonObject{{"type", "number"}}},
                           {"y", QJsonObject{{"type", "number"}}},
                           {"width", QJsonObject{{"type", "number"}}}},
                          QJsonArray{"sourcePath"}));
    tools.append(makeTool("subtitles_get",
                          "Read all subtitle cues with id, startTime, duration, text, and manuallyEdited metadata.",
                          {}));
    tools.append(makeTool("subtitles_update_text",
                          "Update specific subtitle cue text(s) by id without clobbering timing or untouched cues.",
                          {{"id", QJsonObject{{"type", "string"}}},
                           {"text", QJsonObject{{"type", "string"}}},
                           {"updates", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}}}));
    tools.append(makeTool("subtitles_set",
                          "Replace or align subtitle cues while preserving manually edited cues by default.",
                          {{"cues", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}},
                           {"preserveManualEdits", QJsonObject{{"type", "boolean"}}}},
                          QJsonArray{"cues"}));
    tools.append(makeTool("speech_analyze",
                          "Run pure-Qt acoustic pause detection, Chinese/English repeated-take detection, and ASR availability probe.",
                          {{"minPauseSeconds", QJsonObject{{"type", "number"}}},
                           {"noiseFloorDb", QJsonObject{{"type", "number"}}}}));
    tools.append(makeTool("template_read",
                          "Read a bundled DogSC agent guide or motion runtime doc (DogSC-Guide.md, DogSC-Skill.md, DogSCMotion.js, Skill-MotionPackaging.md, Skill-SpeechCut.md, Skill-Subtitles.md).",
                          {{"name", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"name"}));
    tools.append(makeTool("html_create",
                          "Create a custom HTML motion graphics clip (supports optional speechAnchor to snap timing to a subtitle cue).",
                          {{"title", QJsonObject{{"type", "string"}}},
                           {"htmlSource", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"x", QJsonObject{{"type", "number"}}},
                           {"y", QJsonObject{{"type", "number"}}},
                           {"width", QJsonObject{{"type", "number"}}},
                           {"speechAnchor", QJsonObject{{"type", "object"}}}}));
    tools.append(makeTool("html_update",
                          "Update an existing HTML motion graphics clip by id (htmlSource, timing, layout, or speechAnchor).",
                          {{"id", QJsonObject{{"type", "string"}}},
                           {"htmlSource", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"speechAnchor", QJsonObject{{"type", "object"}}}},
                          QJsonArray{"id"}));
    tools.append(makeTool("canvas_snapshot",
                          "Capture a PNG snapshot of the current canvas frame (optionally seeking to time first) for visual self-review.",
                          {{"time", QJsonObject{{"type", "number"}}},
                           {"includeBase64", QJsonObject{{"type", "boolean"}}}}));
    tools.append(makeTool("markers_list",
                          "List all timeline point and range markers with outputTime, duration, kind (point/note/done), and label.",
                          {}));
    tools.append(makeTool("markers_add",
                          "Add a timeline point or range marker at startTime (with optional duration > 0, label, and kind: point/note/done).",
                          {{"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"label", QJsonObject{{"type", "string"}}},
                           {"kind", QJsonObject{{"type", "string"}}}}));
    tools.append(makeTool("markers_update",
                          "Update an existing timeline marker's label, startTime, duration, or status kind (point/note/done).",
                          {{"id", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"label", QJsonObject{{"type", "string"}}},
                           {"kind", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"id"}));
    tools.append(makeTool("markers_delete",
                          "Delete a timeline marker by id, or pass clearAll: true to clear all markers undoably.",
                          {{"id", QJsonObject{{"type", "string"}}},
                           {"clearAll", QJsonObject{{"type", "boolean"}}}}));
    // --- Full-lifecycle MCP tools (v0.4.5) ---
    tools.append(makeTool("app_status",
                          "Check whether DogSC is running, its version, active project, recorder phase, and export status.",
                          {}));
    tools.append(makeTool("app_launch",
                          "Launch DogSC if not already running and optionally bring its window to the foreground.",
                          {{"activate", QJsonObject{{"type", "boolean"}}}}));
    tools.append(makeTool("project_list",
                          "List saved, recent, and recoverable DogSC projects in the projects directory.",
                          {}));
    tools.append(makeTool("project_open",
                          "Open an existing .dogsc project package in the DogSC editor (launches DogSC if needed).",
                          {{"path", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"path"}));
    tools.append(makeTool("project_create",
                          "Create a new empty DogSC project or import a local video file as a new project.",
                          {{"title", QJsonObject{{"type", "string"}}},
                           {"videoPath", QJsonObject{{"type", "string"}}}}));
    tools.append(makeTool("recording_status",
                          "Inspect the current recording setup, phase, devices (displays/windows/cameras/microphones), and elapsed time.",
                          {}));
    tools.append(makeTool("recording_prepare",
                          "Configure recording source (display/window/area), displayId, windowId, title, countdown, microphone, camera, systemAudio, or fps.",
                          {{"source", QJsonObject{{"type", "string"}}},
                           {"displayId", QJsonObject{{"type", "integer"}}},
                           {"windowId", QJsonObject{{"type", "integer"}}},
                           {"title", QJsonObject{{"type", "string"}}},
                           {"countdownEnabled", QJsonObject{{"type", "boolean"}}},
                           {"microphoneId", QJsonObject{{"type", "string"}}},
                           {"cameraId", QJsonObject{{"type", "string"}}},
                           {"systemAudio", QJsonObject{{"type", "boolean"}}},
                           {"fps", QJsonObject{{"type", "integer"}}}}));
    tools.append(makeTool("recording_start",
                          "Start recording with the prepared capture source and settings.",
                          {}));
    tools.append(makeTool("recording_control",
                          "Control an active or completed recording: stop, pause, resume, toggle_pause, marker, cancel_countdown, restart, discard, save, edit, or rename.",
                          {{"command", QJsonObject{{"type", "string"}}},
                           {"title", QJsonObject{{"type", "string"}}}},
                          QJsonArray{"command"}));
    tools.append(makeTool("video_export",
                          "Start exporting the open project as a video file (optional resolution, frameRate, videoCodec, quality, outputDirectory, outputBaseName).",
                          {{"resolution", QJsonObject{{"type", "string"}}},
                           {"frameRate", QJsonObject{{"type", "integer"}}},
                           {"videoCodec", QJsonObject{{"type", "string"}}},
                           {"quality", QJsonObject{{"type", "string"}}},
                           {"outputDirectory", QJsonObject{{"type", "string"}}},
                           {"outputBaseName", QJsonObject{{"type", "string"}}}}));
    tools.append(makeTool("video_export_status",
                          "Check current export progress and output path. Pass waitSeconds (0..60) to poll until completion or timeout.",
                          {{"waitSeconds", QJsonObject{{"type", "number"}}}}));
    tools.append(makeTool("video_export_cancel",
                          "Cancel an in-progress video or audio export.",
                          {}));
    tools.append(makeTool("audio_export",
                          "Start exporting the open project's audio mix (optional outputDirectory, outputBaseName).",
                          {{"outputDirectory", QJsonObject{{"type", "string"}}},
                           {"outputBaseName", QJsonObject{{"type", "string"}}}}));
    tools.append(makeTool("timeline_update",
                          "Atomically patch one or more timeline items by id (segments incl. mediaRotation/quarterTurns/levelDegrees, zooms, 3D motions, camera motions, mosaics, stickers, animations, video clips, audio clips, subtitles).",
                          {{"id", QJsonObject{{"type", "string"}}},
                           {"patch", QJsonObject{{"type", "object"}}},
                           {"changes", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "object"}}}}}}));
    tools.append(makeTool("timeline_add_sticker",
                          "Add a local image file (or package-relative path) as a native sticker overlay clip on the timeline.",
                          {{"path", QJsonObject{{"type", "string"}}},
                           {"startTime", QJsonObject{{"type", "number"}}},
                           {"duration", QJsonObject{{"type", "number"}}},
                           {"x", QJsonObject{{"type", "number"}}},
                           {"y", QJsonObject{{"type", "number"}}},
                           {"width", QJsonObject{{"type", "number"}}},
                           {"opacity", QJsonObject{{"type", "number"}}},
                           {"rotationDegrees", QJsonObject{{"type", "number"}}},
                           {"cornerRadius", QJsonObject{{"type", "number"}}}},
                          QJsonArray{"path"}));
    return {{"tools", tools}};
}

int runMcpServer() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;

        bool useContentLength = false;
        QByteArray jsonBytes;
        if (line.rfind("Content-Length:", 0) == 0 || line.rfind("content-length:", 0) == 0) {
            useContentLength = true;
            constexpr qint64 kMaxMcpPayloadBytes = 16LL * 1024 * 1024;
            bool okLen = false;
            const qint64 len =
                QByteArray::fromStdString(line.substr(15)).trimmed().toLongLong(&okLen);
            while (std::getline(std::cin, line)) {
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty())
                    break;
            }
            if (!okLen || len < 0 || len > kMaxMcpPayloadBytes) {
                writeMcpResponse(
                    QJsonObject{
                        {"jsonrpc", "2.0"},
                        {"id", QJsonValue::Null},
                        {"error",
                         QJsonObject{{"code", -32700},
                                     {"message", "Invalid or oversized Content-Length"}}},
                    },
                    true);
                continue;
            }
            std::string buf(size_t(len), '\0');
            if (len > 0) {
                std::cin.read(buf.data(), std::streamsize(len));
                if (std::cin.gcount() != std::streamsize(len))
                    break;
            }
            jsonBytes = QByteArray(buf.data(), qsizetype(buf.size()));
        } else {
            jsonBytes = QByteArray::fromStdString(line);
        }

        const QJsonObject req = QJsonDocument::fromJson(jsonBytes).object();
        const QString method = req.value(QStringLiteral("method")).toString();
        const bool hasId = req.contains(QStringLiteral("id"));
        const QJsonValue id = req.value(QStringLiteral("id"));

        if (!hasId)
            continue; // notification (e.g. notifications/initialized)

        QJsonObject resp{{"jsonrpc", "2.0"}, {"id", id}};
        if (method == QLatin1String("initialize")) {
            resp["result"] = QJsonObject{
                {"protocolVersion", "2024-11-05"},
                {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                {"serverInfo", QJsonObject{{"name", "dogsc-cli"}, {"version", DOGSC_VERSION}}},
            };
        } else if (method == QLatin1String("ping")) {
            resp["result"] = QJsonObject{};
        } else if (method == QLatin1String("tools/list")) {
            resp["result"] = mcpToolsList();
        } else if (method == QLatin1String("tools/call")) {
            const QJsonObject params = req.value(QStringLiteral("params")).toObject();
            const QString toolName = params.value(QStringLiteral("name")).toString();
            const QJsonObject args = params.value(QStringLiteral("arguments")).toObject();
            HttpResult hr;
            static const QStringList kDirectActionTools = {
                QStringLiteral("media_list"),            QStringLiteral("media_import"),
                QStringLiteral("image_download"),        QStringLiteral("sound_download"),
                QStringLiteral("sound_synth"),           QStringLiteral("timeline_add_audio"),
                QStringLiteral("timeline_add_video"),    QStringLiteral("timeline_add_sticker"),
                QStringLiteral("timeline_update"),       QStringLiteral("subtitles_get"),
                QStringLiteral("subtitles_update_text"), QStringLiteral("subtitles_set"),
                QStringLiteral("speech_analyze"),        QStringLiteral("template_read"),
                QStringLiteral("html_create"),           QStringLiteral("html_update"),
                QStringLiteral("canvas_snapshot"),       QStringLiteral("markers_list"),
                QStringLiteral("markers_add"),           QStringLiteral("markers_update"),
                QStringLiteral("markers_delete"),
            };
            const QByteArray argsPayload = QJsonDocument(args).toJson(QJsonDocument::Compact);

            if (toolName == QLatin1String("app_status")) {
                const BridgeEndpoint ep = resolveBridge();
                if (ep.error.isEmpty())
                    hr = requestBridge(ep, "GET", "/app/status");
                if (!ep.error.isEmpty() || !hr.error.isEmpty() || hr.statusCode < 200 ||
                    hr.statusCode >= 300) {
                    hr.error.clear();
                    hr.statusCode = 200;
                    hr.body = QJsonDocument(QJsonObject{
                                                {QStringLiteral("ok"), true},
                                                {QStringLiteral("running"), false},
                                                {QStringLiteral("version"), QStringLiteral(DOGSC_VERSION)},
                                            })
                                  .toJson(QJsonDocument::Compact);
                }
            } else if (toolName == QLatin1String("app_launch")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                if (!ep.error.isEmpty()) {
                    hr.error = ep.error;
                } else if (args.value(QStringLiteral("activate")).toBool(true)) {
                    hr = requestBridge(ep, "POST", "/app/activate", argsPayload);
                } else {
                    hr = requestBridge(ep, "GET", "/app/status");
                }
            } else if (toolName == QLatin1String("project_list")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/projects/list", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("project_open")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/projects/open", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("project_create")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/projects/create", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("recording_status")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/recording/status", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("recording_prepare")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/recording/prepare", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("recording_start")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/recording/start", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("recording_control")) {
                const BridgeEndpoint ep = ensureDogscRunning();
                hr = ep.error.isEmpty() ? requestBridge(ep, "POST", "/recording/control", argsPayload)
                                        : HttpResult{0, {}, ep.error};
            } else if (toolName == QLatin1String("video_export")) {
                const BridgeEndpoint ep = resolveBridge();
                hr = requestBridge(ep, "POST", "/export/video", argsPayload);
            } else if (toolName == QLatin1String("audio_export")) {
                const BridgeEndpoint ep = resolveBridge();
                hr = requestBridge(ep, "POST", "/export/audio", argsPayload);
            } else if (toolName == QLatin1String("video_export_cancel")) {
                const BridgeEndpoint ep = resolveBridge();
                hr = requestBridge(ep, "POST", "/export/cancel", argsPayload);
            } else if (toolName == QLatin1String("video_export_status")) {
                const BridgeEndpoint ep = resolveBridge();
                const double waitSec =
                    std::clamp(args.value(QStringLiteral("waitSeconds")).toDouble(0.0), 0.0, 60.0);
                QElapsedTimer pollTimer;
                pollTimer.start();
                do {
                    hr = requestBridge(ep, "POST", "/export/status", argsPayload);
                    if (!hr.error.isEmpty() || hr.statusCode < 200 || hr.statusCode >= 300)
                        break;
                    const QJsonObject statusObj = QJsonDocument::fromJson(hr.body).object();
                    if (!statusObj.value(QStringLiteral("isExporting")).toBool(false))
                        break;
                    if (pollTimer.elapsed() >= qint64(waitSec * 1000.0))
                        break;
                    QThread::msleep(500);
                } while (true);
            } else {
                const BridgeEndpoint ep = resolveBridge();
                if (toolName == QLatin1String("dogsc_get_project")) {
                    hr = requestBridge(ep, "GET", "/project");
                } else if (toolName == QLatin1String("dogsc_get_timeline")) {
                    hr = requestBridge(ep, "GET", "/timeline");
                } else if (toolName == QLatin1String("dogsc_apply_actions")) {
                    hr = requestBridge(ep, "POST", "/actions", argsPayload);
                } else if (kDirectActionTools.contains(toolName)) {
                    QJsonObject singleAction = args;
                    singleAction.insert(QStringLiteral("type"), toolName);
                    QJsonObject body{
                        {QStringLiteral("actions"), QJsonArray{singleAction}},
                        {QStringLiteral("undoLabel"), QStringLiteral("MCP: %1").arg(toolName)},
                    };
                    hr = requestBridge(ep, "POST", "/actions",
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
                } else {
                    hr.error = QStringLiteral("Unknown tool: %1").arg(toolName);
                }
            }
            const bool isError = !hr.error.isEmpty() || hr.statusCode < 200 || hr.statusCode >= 300;
            const QString text = !hr.error.isEmpty() ? hr.error : QString::fromUtf8(hr.body);
            resp["result"] = QJsonObject{
                {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}},
                {"isError", isError},
            };
        } else {
            resp["error"] = QJsonObject{{"code", -32601}, {"message", "Method not found: " + method}};
        }
        writeMcpResponse(resp, useContentLength);
    }
    return 0;
}

void printUsage() {
    std::cout << "DogSC CLI & MCP Server v" << DOGSC_VERSION << "\n"
              << "Usage:\n"
              << "  dogsc-cli health               Check open DogSC Agent Bridge status\n"
              << "  dogsc-cli project              Print open project summary JSON\n"
              << "  dogsc-cli timeline             Print timeline snapshot JSON\n"
              << "  dogsc-cli action <json|@file>  Apply atomic actions JSON to open project\n"
              << "  dogsc-cli mcp                  Start stdio JSON-RPC 2.0 MCP Server\n";
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 2) {
        printUsage();
        return 0;
    }
    const QString cmd = args[1].trimmed().toLower();
    if (cmd == QLatin1String("-h") || cmd == QLatin1String("--help") || cmd == QLatin1String("help")) {
        printUsage();
        return 0;
    }
    if (cmd == QLatin1String("mcp"))
        return runMcpServer();

    const BridgeEndpoint ep = resolveBridge();
    HttpResult hr;
    if (cmd == QLatin1String("health")) {
        hr = requestBridge(ep, "GET", "/health");
    } else if (cmd == QLatin1String("project")) {
        hr = requestBridge(ep, "GET", "/project");
    } else if (cmd == QLatin1String("timeline")) {
        hr = requestBridge(ep, "GET", "/timeline");
    } else if (cmd == QLatin1String("action")) {
        QByteArray payload;
        if (args.size() >= 3) {
            const QString arg = args[2];
            if (arg.startsWith(QLatin1Char('@'))) {
                QFile f(arg.mid(1));
                if (!f.open(QIODevice::ReadOnly)) {
                    std::cerr << "Cannot read action file: " << arg.mid(1).toStdString() << "\n";
                    return 2;
                }
                payload = f.readAll();
            } else {
                payload = arg.toUtf8();
            }
        } else {
#ifdef _WIN32
            _setmode(_fileno(stdin), _O_BINARY);
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            std::string all((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
            payload = QByteArray::fromStdString(all);
        }
        hr = requestBridge(ep, "POST", "/actions", payload);
    } else {
        std::cerr << "Unknown command: " << cmd.toStdString() << "\n";
        printUsage();
        return 2;
    }

    if (!hr.error.isEmpty()) {
        std::cerr << hr.error.toStdString() << "\n";
        return 1;
    }
    std::cout << hr.body.constData() << "\n";
    return (hr.statusCode >= 200 && hr.statusCode < 300) ? 0 : 1;
}
