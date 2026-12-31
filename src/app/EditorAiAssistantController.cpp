// In-editor AI Editing Assistant controller implementation.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "EditorAiAssistantController.h"
#include "EditorWindowController.h"
#include "WindowsSpeechTranscriber.h"
#include "core/SpeechAnalysis.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <QClipboard>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace dogsc {
namespace {

QString extractJsonBlock(const QString &text) {
    static const QRegularExpression kFence(
        QStringLiteral("```(?:json)?\\s*(\\{[\\s\\S]*?\\})\\s*```"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = kFence.match(text);
    if (m.hasMatch())
        return m.captured(1);
    const qsizetype firstBrace = text.indexOf(QStringLiteral("{\"actions\""));
    if (firstBrace >= 0) {
        const qsizetype lastBrace = text.lastIndexOf(QLatin1Char('}'));
        if (lastBrace > firstBrace)
            return text.mid(firstBrace, lastBrace - firstBrace + 1);
    }
    return {};
}

QString stripJsonBlock(const QString &text) {
    static const QRegularExpression kFence(
        QStringLiteral("```(?:json)?\\s*\\{[\\s\\S]*?\\}\\s*```"),
        QRegularExpression::CaseInsensitiveOption);
    QString out = text;
    out.remove(kFence);
    return out.trimmed();
}

} // namespace

EditorAiAssistantController::EditorAiAssistantController(EditorWindowController *owner,
                                                         AppPreferences *preferences,
                                                         QObject *parent)
    : QObject(parent), m_owner(owner), m_preferences(preferences),
      m_bridge(std::make_unique<EditorAgentBridge>(owner, this)) {
    connect(m_bridge.get(), &EditorAgentBridge::stateChanged, this,
            &EditorAiAssistantController::bridgeChanged);
    connect(m_bridge.get(), &EditorAgentBridge::activityLogged, this, [this](const QString &s) {
        m_transientStatus = s;
        emit stateChanged();
    });
    if (m_preferences) {
        connect(m_preferences, &AppPreferences::changed, this, [this](const QString &key) {
            if (key.startsWith(QLatin1String("ai."))) {
                syncBridgeWithPreferences();
                emit stateChanged();
            }
        });
    }
}

EditorAiAssistantController::~EditorAiAssistantController() {
    cancelRequest();
    unbind();
}

void EditorAiAssistantController::bind(EditorStore *store, EditorMediaSession *media,
                                       EditorPlaybackController *playback,
                                       EditorTimelineController *timeline,
                                       const QString &packagePath) {
    ++m_sessionGeneration;
    cancelRequest();
    if (m_storeHistoryConnection)
        disconnect(m_storeHistoryConnection);
    m_store = store;
    m_playback = playback;
    m_timeline = timeline;
    m_packagePath = packagePath;
    m_lastEditCanUndo = false;
    m_lastAiEditRevision.reset();
    m_transientStatus.clear();
    m_speechReviewItems.clear();
    m_speechReviewSummary.clear();
    m_speechReviewScanning = false;
    m_transcribingSpeech = false;
    m_cachedAudioFingerprint.clear();
    m_cachedSpeechReviewItems.clear();
    m_cachedSpeechReviewSummary.clear();
    m_scannedSpeechCutRevision.clear();
    m_lastAudioAnalysisReused = false;
    emit speechReviewChanged();
    if (m_store) {
        m_storeHistoryConnection =
            connect(m_store, &EditorStore::historyChanged, this, [this] {
                if (m_lastEditCanUndo &&
                    (!m_store || !m_lastAiEditRevision ||
                     m_store->revision() != *m_lastAiEditRevision)) {
                    m_lastEditCanUndo = false;
                    m_lastAiEditRevision.reset();
                    emit stateChanged();
                }
            });
    }
    m_bridge->bind(store, media, playback, timeline, packagePath);
    syncBridgeWithPreferences();
    loadConversation();
    emit stateChanged();
    emit bridgeChanged();
}

void EditorAiAssistantController::unbind() {
    ++m_sessionGeneration;
    cancelRequest();
    if (m_storeHistoryConnection)
        disconnect(m_storeHistoryConnection);
    m_store = nullptr;
    m_playback = nullptr;
    m_timeline = nullptr;
    m_packagePath.clear();
    m_lastEditCanUndo = false;
    m_lastAiEditRevision.reset();
    m_speechReviewItems.clear();
    m_speechReviewSummary.clear();
    m_speechReviewScanning = false;
    m_transcribingSpeech = false;
    m_messages.clear();
    m_bridge->unbind();
    emit messagesChanged();
    emit stateChanged();
    emit bridgeChanged();
}

void EditorAiAssistantController::syncBridgeWithPreferences() {
    if (!m_bridge)
        return;
    const bool enabled = !m_preferences || m_preferences->agentBridgeEnabled();
    if (enabled && m_store) {
        if (!m_bridge->isRunning())
            m_bridge->start(0);
    } else if (m_bridge->isRunning()) {
        m_bridge->stop();
    }
}

void EditorAiAssistantController::setPanelVisible(bool visible) {
    if (m_panelVisible == visible)
        return;
    m_panelVisible = visible;
    emit panelVisibleChanged();
}

void EditorAiAssistantController::togglePanel() {
    setPanelVisible(!m_panelVisible);
}

bool EditorAiAssistantController::hasApiConfigured() const {
    if (!m_preferences)
        return false;
    if (!m_preferences->aiApiKey().isEmpty())
        return true;
    const QString url = m_preferences->aiApiBaseUrl().toLower();
    return url.contains(QLatin1String("localhost")) || url.contains(QLatin1String("127.0.0.1"));
}

QString EditorAiAssistantController::statusText() const {
    if (isBusy()) {
        const QString prov = provider();
        if (prov == QLatin1String("claude"))
            return QStringLiteral("Claude Code 正在执行剪辑任务…");
        if (prov == QLatin1String("codex"))
            return QStringLiteral("Codex CLI 正在执行剪辑任务…");
        if (prov == QLatin1String("antigravity"))
            return QStringLiteral("Antigravity CLI 正在执行剪辑任务…");
        if (prov == QLatin1String("customCli"))
            return QStringLiteral("外部 CLI Agent 正在执行…");
        return QStringLiteral("AI 正在流式生成并规划剪辑…");
    }
    if (!m_transientStatus.isEmpty())
        return m_transientStatus;
    const QString prov = provider();
    if (prov == QLatin1String("claude"))
        return claudeAvailable() ? QStringLiteral("已就绪：托管本机 Claude Code CLI（直连 Bridge）")
                                 : QStringLiteral("未检测到 claude 命令（请确认已安装并加入 PATH）");
    if (prov == QLatin1String("codex"))
        return codexAvailable() ? QStringLiteral("已就绪：托管本机 Codex CLI（直连 Bridge）")
                                : QStringLiteral("未检测到 codex 命令（请确认已安装并加入 PATH）");
    if (prov == QLatin1String("antigravity"))
        return antigravityAvailable()
                   ? QStringLiteral("已就绪：托管本机 Antigravity CLI（直连 Bridge）")
                   : QStringLiteral("未检测到 antigravity / agy 命令（请确认已安装并加入 PATH）");
    if (prov == QLatin1String("customCli")) {
        const QString cmd = m_preferences ? m_preferences->aiCustomCliCommand() : QString{};
        return cmd.isEmpty() ? QStringLiteral("请在「设置 → AI」配置自定义 CLI 命令")
                             : QStringLiteral("托管 CLI：%1").arg(cmd);
    }
    if (hasApiConfigured())
        return QStringLiteral("已连接模型（SSE 流式）：%1").arg(m_preferences->aiModel());
    return QStringLiteral("本地快捷指令模式（支持配置 OpenAI 兼容模型或切换 Claude / Codex / Antigravity CLI）");
}

QString EditorAiAssistantController::provider() const {
    return m_preferences ? m_preferences->aiProvider() : QStringLiteral("builtin");
}

void EditorAiAssistantController::setProvider(const QString &provider) {
    if (m_preferences)
        m_preferences->setAiProvider(provider);
    m_transientStatus.clear();
    emit stateChanged();
}

bool EditorAiAssistantController::claudeAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("claude")).isEmpty();
}

bool EditorAiAssistantController::codexAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("codex")).isEmpty();
}

bool EditorAiAssistantController::antigravityAvailable() const {
    return !QStandardPaths::findExecutable(QStringLiteral("antigravity")).isEmpty() ||
           !QStandardPaths::findExecutable(QStringLiteral("agy")).isEmpty();
}

QString EditorAiAssistantController::cliPath() const {
    const QString beside =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("dogsc-cli.exe"));
    if (QFileInfo::exists(beside))
        return beside;
    return QStandardPaths::findExecutable(QStringLiteral("dogsc-cli"));
}

void EditorAiAssistantController::refreshCliAvailability() {
    emit stateChanged();
}

void EditorAiAssistantController::checkCliUpdate(const QString &providerId) {
    ++m_cliUpdateGeneration;
    if (m_cliUpdateProcess) {
        QProcess *oldProc = m_cliUpdateProcess;
        m_cliUpdateProcess = nullptr;
        oldProc->disconnect(this);
        if (oldProc->state() != QProcess::NotRunning) {
            oldProc->kill();
            oldProc->waitForFinished(1000);
        }
        oldProc->deleteLater();
    }
    const quint64 gen = m_cliUpdateGeneration;
    const QString target = providerId.trimmed().isEmpty() ? provider() : providerId.trimmed();
    m_cliUpdateState = QStringLiteral("checking");
    m_cliUpdateMessage = QStringLiteral("正在检测 %1 CLI 状态…").arg(target);
    emit cliUpdateChanged();
    emit stateChanged();

    QPointer<EditorAiAssistantController> weak(this);
    auto finish = [weak, gen](const QString &state, const QString &message) {
        if (!weak || weak->m_cliUpdateGeneration != gen)
            return;
        weak->m_cliUpdateState = state;
        weak->m_cliUpdateMessage = message;
        emit weak->cliUpdateChanged();
        emit weak->stateChanged();
    };
    if (cliUpdateRunner) {
        cliUpdateRunner(target, finish);
        return;
    }
    QString exe;
    if (target == QLatin1String("claude"))
        exe = QStandardPaths::findExecutable(QStringLiteral("claude"));
    else if (target == QLatin1String("codex"))
        exe = QStandardPaths::findExecutable(QStringLiteral("codex"));
    else if (target == QLatin1String("antigravity")) {
        exe = QStandardPaths::findExecutable(QStringLiteral("antigravity"));
        if (exe.isEmpty())
            exe = QStandardPaths::findExecutable(QStringLiteral("agy"));
    } else {
        exe = cliPath();
    }
    if (exe.isEmpty()) {
        finish(QStringLiteral("failed"),
               QStringLiteral("未检测到 %1 可执行文件，请确认已安装并加入 PATH").arg(target));
        return;
    }
    auto *proc = new QProcess(this);
    m_cliUpdateProcess = proc;
    proc->setWorkingDirectory(QDir::tempPath());
    proc->setProcessChannelMode(QProcess::MergedChannels);
    auto handled = std::make_shared<bool>(false);
    auto *timeoutTimer = new QTimer(proc);
    timeoutTimer->setSingleShot(true);
    connect(timeoutTimer, &QTimer::timeout, this, [weak, proc, handled, finish, target] {
        if (*handled)
            return;
        *handled = true;
        if (weak && weak->m_cliUpdateProcess == proc)
            weak->m_cliUpdateProcess = nullptr;
        if (proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(1000);
        }
        proc->deleteLater();
        finish(QStringLiteral("failed"), QStringLiteral("%1 检测超时").arg(target));
    });
    connect(proc, &QProcess::errorOccurred, this, [weak, proc, timeoutTimer, handled, finish](QProcess::ProcessError) {
        if (*handled)
            return;
        *handled = true;
        timeoutTimer->stop();
        if (weak && weak->m_cliUpdateProcess == proc)
            weak->m_cliUpdateProcess = nullptr;
        const QString err = proc->errorString();
        proc->deleteLater();
        finish(QStringLiteral("failed"), QStringLiteral("检测失败：%1").arg(err));
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [weak, proc, timeoutTimer, handled, finish, target](int exitCode, QProcess::ExitStatus) {
                if (*handled)
                    return;
                *handled = true;
                timeoutTimer->stop();
                if (weak && weak->m_cliUpdateProcess == proc)
                    weak->m_cliUpdateProcess = nullptr;
                const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
                proc->deleteLater();
                if (exitCode == 0) {
                    const QString firstLine = out.section(QLatin1Char('\n'), 0, 0).trimmed();
                    finish(QStringLiteral("upToDate"),
                           firstLine.isEmpty() ? QStringLiteral("%1 CLI 可用").arg(target)
                                               : QStringLiteral("%1 已就绪：%2").arg(target, firstLine));
                } else {
                    finish(QStringLiteral("failed"),
                           QStringLiteral("%1 检测返回错误（退出码 %2）").arg(target).arg(exitCode));
                }
            });
    timeoutTimer->start(10000);
    proc->start(exe, {QStringLiteral("--version")});
}

QString EditorAiAssistantController::conversationFilePath() const {
    if (m_packagePath.isEmpty())
        return {};
    return QDir(m_packagePath).filePath(QStringLiteral("AI/conversation.json"));
}

void EditorAiAssistantController::loadConversation() {
    m_messages.clear();
    const QString path = conversationFilePath();
    if (!path.isEmpty()) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const auto arr = QJsonDocument::fromJson(f.readAll()).array();
            for (const auto &v : arr) {
                if (v.isObject())
                    m_messages.push_back(v.toObject().toVariantMap());
            }
        }
    }
    emit messagesChanged();
}

void EditorAiAssistantController::saveConversation() const {
    const QString path = conversationFilePath();
    if (path.isEmpty())
        return;
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return;
    QJsonArray arr;
    for (const auto &v : m_messages)
        arr.append(QJsonObject::fromVariantMap(v.toMap()));
    const QByteArray payload = QJsonDocument(arr).toJson(QJsonDocument::Indented);
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (f.open(QIODevice::WriteOnly) && f.write(payload) == payload.size())
        f.commit();
    else
        f.cancelWriting();
}

void EditorAiAssistantController::appendMessage(const QString &role, const QString &text,
                                                const QString &actionSummary, bool edited) {
    m_messages.push_back(QVariantMap{
        {QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper()},
        {QStringLiteral("role"), role},
        {QStringLiteral("text"), text},
        {QStringLiteral("actionSummary"), actionSummary},
        {QStringLiteral("edited"), edited},
        {QStringLiteral("timestamp"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"))},
    });
    if (edited && m_store && m_store->canUndo()) {
        m_lastEditCanUndo = true;
        m_lastAiEditRevision = m_store->revision();
    }
    saveConversation();
    emit messagesChanged();
    emit stateChanged();
}

void EditorAiAssistantController::updateStreamingMessage(int index, const QString &text,
                                                         const QString &actionSummary,
                                                         bool edited) {
    if (index < 0 || index >= m_messages.size())
        return;
    auto m = m_messages[index].toMap();
    m[QStringLiteral("text")] = text;
    if (!actionSummary.isEmpty())
        m[QStringLiteral("actionSummary")] = actionSummary;
    if (edited) {
        m[QStringLiteral("edited")] = true;
        if (m_store && m_store->canUndo()) {
            m_lastEditCanUndo = true;
            m_lastAiEditRevision = m_store->revision();
        }
    }
    m_messages[index] = m;
    emit messagesChanged();
    emit stateChanged();
}

void EditorAiAssistantController::clearConversation() {
    cancelRequest();
    m_messages.clear();
    m_lastEditCanUndo = false;
    m_lastAiEditRevision.reset();
    m_transientStatus.clear();
    saveConversation();
    emit messagesChanged();
    emit stateChanged();
}

void EditorAiAssistantController::undoLastAiEdit() {
    if (!canUndoLastEdit()) {
        m_lastEditCanUndo = false;
        m_lastAiEditRevision.reset();
        emit stateChanged();
        return;
    }
    if (m_store->undo()) {
        m_lastEditCanUndo = false;
        m_lastAiEditRevision.reset();
        appendMessage(QStringLiteral("assistant"), QStringLiteral("已撤销上一次 AI 剪辑修改。"));
    }
}

void EditorAiAssistantController::copyBridgeInfo() {
    if (!m_bridge || !m_bridge->isRunning())
        return;
    const QString info = QStringLiteral("DOGSC_BRIDGE_URL=%1\nDOGSC_BRIDGE_TOKEN=%2\n"
                                        "# 发现文件：%3")
                             .arg(m_bridge->endpointUrl(), m_bridge->token(),
                                  m_bridge->discoveryFilePath());
    if (auto *cb = QGuiApplication::clipboard())
        cb->setText(info);
    m_transientStatus = QStringLiteral("已复制本地 Agent Bridge 连接信息到剪贴板");
    emit stateChanged();
}

QString EditorAiAssistantController::asrAvailabilityBadge() const {
    return WindowsSpeechTranscriber::probeAvailability(m_preferences).badgeLabel;
}

void EditorAiAssistantController::clearTurnProgress() {
    if (m_turnProgressSteps.isEmpty())
        return;
    m_turnProgressSteps.clear();
    emit turnProgressChanged();
}

void EditorAiAssistantController::setTurnStep(const QString &id, const QString &title,
                                              const QString &detail, const QString &state) {
    QVariantMap entry{
        {QStringLiteral("id"), id},
        {QStringLiteral("title"), title},
        {QStringLiteral("detail"), detail},
        {QStringLiteral("state"), state},
    };
    bool updated = false;
    for (int i = 0; i < m_turnProgressSteps.size(); ++i) {
        if (m_turnProgressSteps[i].toMap().value(QStringLiteral("id")).toString() == id) {
            m_turnProgressSteps[i] = entry;
            updated = true;
            break;
        }
    }
    if (!updated)
        m_turnProgressSteps.append(entry);
    emit turnProgressChanged();
}

void EditorAiAssistantController::cancelRequest() {
    if (m_activeReply) {
        m_activeReply->abort();
        m_activeReply->deleteLater();
        m_activeReply = nullptr;
    }
    if (m_cliProcess) {
        if (m_cliProcess->state() != QProcess::NotRunning) {
            m_cliProcess->kill();
            m_cliProcess->waitForFinished(1000);
        }
        m_cliProcess->deleteLater();
        m_cliProcess = nullptr;
    }
    ++m_cliUpdateGeneration;
    if (m_cliUpdateProcess) {
        QProcess *oldUpdate = m_cliUpdateProcess;
        m_cliUpdateProcess = nullptr;
        oldUpdate->disconnect(this);
        if (oldUpdate->state() != QProcess::NotRunning) {
            oldUpdate->kill();
            oldUpdate->waitForFinished(1000);
        }
        oldUpdate->deleteLater();
    }
    m_streamingMessageIndex = -1;
    if (m_timeline)
        m_timeline->clearAgentTimelineFeedback();
    clearTurnProgress();
    emit stateChanged();
}

void EditorAiAssistantController::sendPrompt(const QString &prompt) {
    const QString trimmed = prompt.trimmed();
    if (trimmed.isEmpty() || !m_store)
        return;
    m_lastUserPrompt = trimmed;
    clearTurnProgress();
    setTurnStep(QStringLiteral("inspect"), QStringLiteral("读取时间线与上下文"),
                trimmed.left(32), QStringLiteral("running"));
    if (m_timeline) {
        const double inspectAt =
            (m_owner && m_owner->playbackController()) ? m_owner->playbackController()->outputTime()
                                                       : 0.0;
        m_timeline->showAgentTimelineFeedback(
            inspectAt, QStringLiteral("正在分析时间线与语音上下文"), {}, 4500);
    }
    appendMessage(QStringLiteral("user"), trimmed);
    const QString prov = provider();
    if (prov == QLatin1String("claude") || prov == QLatin1String("codex") ||
        prov == QLatin1String("antigravity") || prov == QLatin1String("customCli")) {
        setTurnStep(QStringLiteral("inspect"), QStringLiteral("读取时间线与上下文"),
                    QStringLiteral("已就绪"), QStringLiteral("done"));
        setTurnStep(QStringLiteral("exec"), QStringLiteral("调用本地托管 CLI"), prov,
                    QStringLiteral("running"));
        sendCliPrompt(trimmed);
        return;
    }
    if (hasApiConfigured())
        sendRemoteCompletion(trimmed, 0);
    else
        handleLocalSmartCommand(trimmed);
}

void EditorAiAssistantController::handleLocalSmartCommand(const QString &prompt) {
    const QString lower = prompt.toLower();
    QJsonArray actions;

    // Parse common Chinese & English editing commands deterministically.
    static const QRegularExpression kQuoted(QStringLiteral("[：:\"“「]([^\"”」\\n]+)[”」\"]?"));
    const auto qMatch = kQuoted.match(prompt);
    const QString extracted = qMatch.hasMatch() ? qMatch.captured(1).trimmed() : QString{};

    if (lower.contains(QStringLiteral("撤销")) || lower == QLatin1String("undo")) {
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("undo")}});
    } else if (lower.contains(QStringLiteral("清理字幕")) || lower.contains(QStringLiteral("clean subtitle"))) {
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("cleanSubtitles")}});
    } else if (lower.contains(QStringLiteral("字幕")) || lower.contains(QStringLiteral("subtitle"))) {
        const QString text = extracted.isEmpty() ? QStringLiteral("这里是一条字幕") : extracted;
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("addSubtitle")},
                                   {QStringLiteral("text"), text},
                                   {QStringLiteral("duration"), 2.8}});
    } else if (lower.contains(QStringLiteral("动效")) || lower.contains(QStringLiteral("标题")) ||
               lower.contains(QStringLiteral("卡片")) || lower.contains(QStringLiteral("步骤")) ||
               lower.contains(QStringLiteral("animation"))) {
        QString tpl = QStringLiteral("lowerThird");
        if (lower.contains(QStringLiteral("大标题")) || lower.contains(QStringLiteral("headline")))
            tpl = QStringLiteral("headline");
        else if (lower.contains(QStringLiteral("徽章")) || lower.contains(QStringLiteral("标注")) ||
                 lower.contains(QStringLiteral("badge")))
            tpl = QStringLiteral("calloutBadge");
        else if (lower.contains(QStringLiteral("步骤")) || lower.contains(QStringLiteral("step")))
            tpl = QStringLiteral("stepCounter");
        else if (lower.contains(QStringLiteral("引用")) || lower.contains(QStringLiteral("quote")))
            tpl = QStringLiteral("quoteCard");
        const QString title = extracted.isEmpty() ? QStringLiteral("核心亮点") : extracted;
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("addAnimation")},
                                   {QStringLiteral("template"), tpl},
                                   {QStringLiteral("title"), title},
                                   {QStringLiteral("subtitle"), QStringLiteral("DogSC 动态标注")},
                                   {QStringLiteral("duration"), 3.0}});
    } else if (lower.contains(QStringLiteral("放大")) || lower.contains(QStringLiteral("缩放")) ||
               lower.contains(QStringLiteral("zoom"))) {
        static const QRegularExpression kScaleRe(QStringLiteral("([1-4](?:\\.[0-9]+)?)\\s*[xX×倍]"));
        const auto m = kScaleRe.match(prompt);
        const double scale = m.hasMatch() ? m.captured(1).toDouble() : 1.8;
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("addZoom")},
                                   {QStringLiteral("scale"), scale},
                                   {QStringLiteral("duration"), 2.2}});
    } else if (lower.contains(QStringLiteral("分割")) || lower.contains(QStringLiteral("切开")) ||
               lower.contains(QStringLiteral("split"))) {
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("splitSegment")}});
    } else if (lower.contains(QStringLiteral("倍速")) || lower.contains(QStringLiteral("加速")) ||
               lower.contains(QStringLiteral("speed"))) {
        static const QRegularExpression kRateRe(QStringLiteral("([1-4](?:\\.[0-9]+)?)\\s*[xX×倍]"));
        const auto m = kRateRe.match(prompt);
        const double rate = m.hasMatch() ? m.captured(1).toDouble() : 1.5;
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("setSegmentRate")},
                                   {QStringLiteral("rate"), rate}});
    } else if (lower.contains(QStringLiteral("黑场")) || lower.contains(QStringLiteral("dip"))) {
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("setSegmentTransition")},
                                   {QStringLiteral("kind"), QStringLiteral("dipToBlack")},
                                   {QStringLiteral("duration"), 0.45}});
    } else if (lower.contains(QStringLiteral("避让")) || lower.contains(QStringLiteral("duck"))) {
        actions.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("setAudioDucking")},
                                   {QStringLiteral("ducksUnderSpeech"), true}});
    }

    if (actions.isEmpty()) {
        const auto summary = m_bridge->projectSummaryJson();
        const auto counts = summary.value(QStringLiteral("counts")).toObject();
        appendMessage(
            QStringLiteral("assistant"),
            QStringLiteral("当前项目「%1」时长 %2s（%3 段录屏、%4 条字幕、%5 个缩放、%6 个动效）。\n"
                           "你可以直接输入例如：「添加字幕：欢迎观看」「添加步骤动效：第一步」「重点放大 2×」「在当前位置分割」「清理字幕」，"
                           "或在「设置 → AI」配置 OpenAI 兼容 API Key 后使用自然语言自由对话剪辑。")
                .arg(summary.value(QStringLiteral("title")).toString())
                .arg(summary.value(QStringLiteral("duration")).toDouble(), 0, 'f', 1)
                .arg(counts.value(QStringLiteral("segments")).toInt())
                .arg(counts.value(QStringLiteral("subtitleCues")).toInt())
                .arg(counts.value(QStringLiteral("zoomClips")).toInt())
                .arg(counts.value(QStringLiteral("animationClips")).toInt()));
        return;
    }

    const QJsonObject res = m_bridge->executeActions(actions, QStringLiteral("AI 快捷剪辑"));
    if (res.value(QStringLiteral("ok")).toBool()) {
        const QString sum = res.value(QStringLiteral("summary")).toString();
        appendMessage(QStringLiteral("assistant"),
                      QStringLiteral("已完成剪辑操作：%1。如果不满意可随时点击撤销。").arg(sum),
                      sum, true);
    } else {
        appendMessage(QStringLiteral("assistant"),
                      QStringLiteral("未能执行该操作：%1")
                          .arg(res.value(QStringLiteral("error")).toString()));
    }
}

void EditorAiAssistantController::sendCliPrompt(const QString &prompt) {
    cancelRequest();
    const QString prov = provider();
    QString program;
    QStringList args;
    const QString cliExe = cliPath();
    const QString bridgeHint =
        QStringLiteral("[DogSC Agent Bridge 已连接]\n"
                       "环境变量已注入 DOGSC_BRIDGE_URL=%1、DOGSC_BRIDGE_TOKEN、DOGSC_BRIDGE_FILE=%2%3\n"
                       "请先区分用户是在咨询讨论还是明确要求修改时间线；仅咨询时只给建议不要直接改动项目。"
                       "写入动作前先读取最新 timeline（含 revision），并在 POST /action 时透传 revision；删除片段统一使用 removeClips 并核对全部 ID，避免局部删除。"
                       "时间线标记（recordingMarkers）包含 kind=point（锚点）、note（待执行的画面/包装指示）、done（已完成）：动效与包装任务优先响应 note 标记并跳过 done 标记；更新或添加动效/HTML 片段时，除非用户明确要求，严禁删除或重复生成已有音频片段（audioClips）。"
                       "处理字幕时：保留用户已有的手动字幕且不要无故清空；口播内容保留自然口语与表达节奏、不要过度书面化；时间轴对齐真实开口点并平滑填补合理语间小空隙。\n"
                       "请通过 dogsc-cli（project / timeline / action）或 HTTP Bridge 协助用户完成以下需求：\n\n%4")
            .arg(m_bridge ? m_bridge->endpointUrl() : QString{},
                 m_bridge ? m_bridge->discoveryFilePath() : QString{},
                 cliExe.isEmpty() ? QString{} : QStringLiteral("、DOGSC_CLI_PATH=%1").arg(cliExe),
                 prompt);

    if (prov == QLatin1String("claude")) {
        program = QStandardPaths::findExecutable(QStringLiteral("claude"));
        if (program.isEmpty()) {
            appendMessage(QStringLiteral("assistant"),
                          QStringLiteral("未在本机 PATH 中找到 `claude` 命令。\n"
                                         "请先安装 Claude Code CLI，或点击上方切回「内置模型」模式。"));
            return;
        }
        args << QStringLiteral("-p") << bridgeHint;
    } else if (prov == QLatin1String("codex")) {
        program = QStandardPaths::findExecutable(QStringLiteral("codex"));
        if (program.isEmpty()) {
            appendMessage(QStringLiteral("assistant"),
                          QStringLiteral("未在本机 PATH 中找到 `codex` 命令。\n"
                                         "请先安装 Codex CLI，或点击上方切回「内置模型」模式。"));
            return;
        }
        args << QStringLiteral("exec") << bridgeHint;
    } else if (prov == QLatin1String("antigravity")) {
        program = QStandardPaths::findExecutable(QStringLiteral("antigravity"));
        if (program.isEmpty())
            program = QStandardPaths::findExecutable(QStringLiteral("agy"));
        if (program.isEmpty()) {
            appendMessage(QStringLiteral("assistant"),
                          QStringLiteral("未在本机 PATH 中找到 `antigravity` 或 `agy` 命令。\n"
                                         "请先安装 Antigravity CLI，或点击上方切回「内置模型」模式。"));
            return;
        }
        args << QStringLiteral("chat") << bridgeHint;
    } else {
        const QString rawCmd = m_preferences ? m_preferences->aiCustomCliCommand() : QString{};
        const QStringList tokens = QProcess::splitCommand(rawCmd);
        if (tokens.isEmpty()) {
            appendMessage(QStringLiteral("assistant"),
                          QStringLiteral("请在「设置 → AI」配置自定义 CLI 命令（例如 `claude -p` 或本地脚本路径）。"));
            return;
        }
        program = tokens.first();
        args = tokens.mid(1);
        args << bridgeHint;
    }

    appendMessage(QStringLiteral("assistant"), QStringLiteral("正在连接 %1…").arg(prov));
    m_streamingMessageIndex = int(m_messages.size()) - 1;
    m_streamingContent.clear();

    auto *proc = new QProcess(this);
    m_cliProcess = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);
    proc->setWorkingDirectory(QDir::tempPath());

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!m_packagePath.isEmpty())
        env.insert(QStringLiteral("DOGSC_PROJECT_PATH"), m_packagePath);
    if (m_bridge && m_bridge->isRunning()) {
        env.insert(QStringLiteral("DOGSC_BRIDGE_URL"), m_bridge->endpointUrl());
        env.insert(QStringLiteral("DOGSC_BRIDGE_TOKEN"), m_bridge->token());
        env.insert(QStringLiteral("DOGSC_BRIDGE_FILE"), m_bridge->discoveryFilePath());
    }
    if (!cliExe.isEmpty())
        env.insert(QStringLiteral("DOGSC_CLI_PATH"), cliExe);
    proc->setProcessEnvironment(env);

    const auto undoBefore = m_store ? m_store->undoActionName() : QString{};
    const quint64 revBefore = m_store ? m_store->revision() : 0;
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc] {
        const QString chunk = QString::fromUtf8(proc->readAllStandardOutput());
        if (chunk.isEmpty())
            return;
        m_streamingContent += chunk;
        updateStreamingMessage(m_streamingMessageIndex, m_streamingContent.trimmed());
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError) {
        if (m_cliProcess != proc)
            return;
        const QString err = proc->errorString();
        m_cliProcess = nullptr;
        proc->deleteLater();
        updateStreamingMessage(m_streamingMessageIndex,
                               QStringLiteral("启动 CLI 失败：%1").arg(err));
        m_streamingMessageIndex = -1;
        saveConversation();
        emit stateChanged();
    });
    connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, proc, undoBefore, revBefore](int exitCode, QProcess::ExitStatus) {
                const QString tail = QString::fromUtf8(proc->readAllStandardOutput());
                if (!tail.isEmpty())
                    m_streamingContent += tail;
                const int msgIdx = m_streamingMessageIndex;
                m_streamingMessageIndex = -1;
                if (m_cliProcess == proc)
                    m_cliProcess = nullptr;
                proc->deleteLater();

                const QString finalText = m_streamingContent.trimmed().isEmpty()
                                              ? QStringLiteral("CLI 执行结束（退出码 %1）。").arg(exitCode)
                                              : m_streamingContent.trimmed();
                const bool editedByBridge =
                    m_store && m_store->canUndo() &&
                    (m_store->revision() != revBefore || m_store->undoActionName() != undoBefore);
                updateStreamingMessage(msgIdx, finalText,
                                       editedByBridge ? m_store->undoActionName() : QString{},
                                       editedByBridge);
                saveConversation();
                emit stateChanged();
            });

    proc->start(program, args);
    emit stateChanged();
}

void EditorAiAssistantController::sendRemoteCompletion(const QString &prompt, int turnIndex,
                                                       const QString &extraToolContext) {
    if (turnIndex == 0)
        cancelRequest();
    else if (m_activeReply) {
        m_activeReply->deleteLater();
        m_activeReply = nullptr;
    }

    QString baseUrl = m_preferences ? m_preferences->aiApiBaseUrl() : QStringLiteral("https://api.openai.com/v1");
    while (baseUrl.endsWith(QLatin1Char('/')))
        baseUrl.chop(1);
    const QUrl endpoint(baseUrl + QStringLiteral("/chat/completions"));
    QNetworkRequest req(endpoint);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "text/event-stream, application/json");
    const QString apiKey = m_preferences ? m_preferences->aiApiKey() : QString{};
    if (!apiKey.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + apiKey).toUtf8());

    const QString snapshot =
        QString::fromUtf8(QJsonDocument(m_bridge->timelineSnapshotJson()).toJson(QJsonDocument::Compact));
    const QString sysPrompt = QStringLiteral(
        "你是 DogSC 视频剪辑助手。请用中文简洁回复用户。\n"
        "0) 先判断意图：若用户只是咨询、评估或讨论剪辑方案，直接给出建议，不要输出修改动作；仅在用户明确要求剪辑时才输出 actions。\n"
        "1) 如需先查询项目最新状态，可在回复中输出 ```json {\"query\":\"timeline\"} ```（或 \"project\"），系统会自动回传含 revision 的最新 JSON。\n"
        "2) 如需修改时间线，请在回复末尾输出 ```json {\"actions\":[...]} ```：\n"
        "支持 type：addSubtitle, importSrt, cleanSubtitles, setSubtitleStyle, addZoom, "
        "addAnimation, splitSegment, cutTimeline (支持 pauseGroups:[{id,keep}] 或 ranges:[{startTime,endTime}]), "
        "setSegmentRate, setSegmentTransition, setSegmentStyle, "
        "setCanvasStyle, setAudioDucking, removeClips, seek, undo, redo。\n"
        "3) 字幕、标记与音轨保护：区分口播与操作演示；口播保留自然口语与停顿语感，不要过度书面化；保留已有手动字幕，除非用户明确要求否则不要清空或覆盖；调整字幕时间时优先对齐真实开口点并平滑填补合理语间短空隙。删除片段请用 removeClips 传入完整 ids 列表以保证相邻缩放/运镜正确恢复。优先执行 recordingMarkers 中 kind 为 note 的标记指示并跳过 done 标记；执行动效或 html_update 编辑时严禁无故删除或重复添加已有 audioClips。\n"
        "4) 动效 addAnimation 的 template 可选：lowerThird, headline, calloutBadge, stepCounter, quoteCard, customHtml（当为 customHtml 时可传 htmlSource 字段编写任意 HTML/CSS/SVG/JS 透明动效，时间钩子为 window.__dogscSetTime(localTime, progress, duration)）。\n"
        "当前时间线快照：%1")
                                  .arg(snapshot);

    QJsonArray msgs;
    msgs.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("system")},
                            {QStringLiteral("content"), sysPrompt}});
    const int historyStart = std::max(0, int(m_messages.size()) - 10);
    for (int i = historyStart; i < m_messages.size(); ++i) {
        const auto m = m_messages[i].toMap();
        const QString r = m.value(QStringLiteral("role")).toString();
        const QString t = m.value(QStringLiteral("text")).toString();
        if ((r == QLatin1String("user") || r == QLatin1String("assistant")) && !t.isEmpty()) {
            msgs.append(QJsonObject{{QStringLiteral("role"), r},
                                    {QStringLiteral("content"), t}});
        }
    }
    if (msgs.size() == 1) {
        msgs.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), prompt}});
    }
    if (!extraToolContext.isEmpty()) {
        msgs.append(QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), extraToolContext}});
    }

    if (turnIndex == 0 || m_streamingMessageIndex < 0) {
        appendMessage(QStringLiteral("assistant"), QStringLiteral("…"));
        m_streamingMessageIndex = int(m_messages.size()) - 1;
    }
    m_remoteTurnIndex = turnIndex;
    m_sseBuffer.clear();
    m_rawResponse.clear();
    m_streamingContent.clear();

    const QJsonObject payload{
        {QStringLiteral("model"), m_preferences ? m_preferences->aiModel() : QStringLiteral("gpt-4o-mini")},
        {QStringLiteral("messages"), msgs},
        {QStringLiteral("temperature"), 0.3},
        {QStringLiteral("stream"), true},
    };
    m_activeReply = m_nam.post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    emit stateChanged();

    connect(m_activeReply, &QNetworkReply::readyRead, this, [this]() {
        if (!m_activeReply)
            return;
        const QByteArray chunk = m_activeReply->readAll();
        if (chunk.isEmpty())
            return;
        m_rawResponse.append(chunk);
        m_sseBuffer.append(chunk);
        bool updated = false;
        while (true) {
            const qsizetype nl = m_sseBuffer.indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray line = m_sseBuffer.left(nl).trimmed();
            m_sseBuffer.remove(0, nl + 1);
            if (!line.startsWith("data:"))
                continue;
            const QByteArray data = line.mid(5).trimmed();
            if (data.isEmpty() || data == "[DONE]")
                continue;
            const QJsonObject obj = QJsonDocument::fromJson(data).object();
            const QJsonArray choices = obj.value(QStringLiteral("choices")).toArray();
            if (choices.isEmpty())
                continue;
            const QJsonObject delta = choices.first().toObject().value(QStringLiteral("delta")).toObject();
            const QString piece = delta.value(QStringLiteral("content")).toString();
            if (!piece.isEmpty()) {
                m_streamingContent += piece;
                updated = true;
            }
        }
        if (updated)
            updateStreamingMessage(m_streamingMessageIndex, m_streamingContent);
    });

    connect(m_activeReply, &QNetworkReply::finished, this, [this]() {
        QPointer<QNetworkReply> reply = m_activeReply;
        m_activeReply = nullptr;
        const int msgIdx = m_streamingMessageIndex;
        const int turnIdx = m_remoteTurnIndex;
        emit stateChanged();
        if (!reply)
            return;
        const auto err = reply->error();
        const QByteArray tail = reply->readAll();
        if (!tail.isEmpty())
            m_rawResponse.append(tail);
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (err == QNetworkReply::OperationCanceledError) {
            m_streamingMessageIndex = -1;
            return;
        }
        if (err != QNetworkReply::NoError) {
            m_streamingMessageIndex = -1;
            updateStreamingMessage(
                msgIdx,
                QStringLiteral("AI 接口调用失败：%1\n请检查「设置 → AI」中的接口地址、模型名称或 API Key。")
                    .arg(errStr));
            saveConversation();
            return;
        }
        QString content = m_streamingContent;
        if (content.isEmpty()) {
            // Non-streaming JSON fallback for local gateways that ignore stream=true.
            const auto doc = QJsonDocument::fromJson(m_rawResponse).object();
            const auto choices = doc.value(QStringLiteral("choices")).toArray();
            content = choices.isEmpty()
                          ? QString{}
                          : choices.first().toObject().value(QStringLiteral("message")).toObject()
                                .value(QStringLiteral("content")).toString();
        }
        if (content.isEmpty()) {
            m_streamingMessageIndex = -1;
            updateStreamingMessage(msgIdx, QStringLiteral("模型返回了空内容，请重试。"));
            saveConversation();
            return;
        }
        handleRemoteReply(content, msgIdx, turnIdx);
    });
}

void EditorAiAssistantController::handleRemoteReply(const QString &content, int messageIndex,
                                                    int turnIndex) {
    const QString jsonStr = extractJsonBlock(content);
    QString display = stripJsonBlock(content);
    QString actionSummary;
    bool edited = false;

    if (!jsonStr.isEmpty()) {
        const auto obj = QJsonDocument::fromJson(jsonStr.toUtf8()).object();
        // Multi-turn query tool call: fetch fresh project/timeline JSON and continue.
        const QString queryKind = obj.value(QStringLiteral("query")).toString();
        if (!queryKind.isEmpty() && turnIndex < 2 && m_bridge) {
            const QJsonObject queried = queryKind == QLatin1String("project")
                                            ? m_bridge->projectSummaryJson()
                                            : m_bridge->timelineSnapshotJson();
            const QString toolFeedback =
                QStringLiteral("[查询结果 %1]\n%2\n请基于以上最新数据给出最终答复或输出 actions JSON。")
                    .arg(queryKind,
                         QString::fromUtf8(QJsonDocument(queried).toJson(QJsonDocument::Compact)));
            updateStreamingMessage(messageIndex,
                                   QStringLiteral("正在核对%1数据并继续规划…")
                                       .arg(queryKind == QLatin1String("project") ? QStringLiteral("项目")
                                                                                  : QStringLiteral("时间线")));
            sendRemoteCompletion(m_lastUserPrompt, turnIndex + 1, toolFeedback);
            return;
        }

        const auto actions = obj.value(QStringLiteral("actions")).toArray();
        if (!actions.isEmpty()) {
            const auto res = m_bridge->executeActions(actions, QStringLiteral("AI 助手编辑"));
            if (res.value(QStringLiteral("ok")).toBool()) {
                actionSummary = res.value(QStringLiteral("summary")).toString();
                edited = !actionSummary.isEmpty();
            } else {
                const QString err = res.value(QStringLiteral("error")).toString();
                if (!err.isEmpty())
                    display += (display.isEmpty() ? QString{} : QStringLiteral("\n")) +
                               QStringLiteral("（执行动作提示：%1）").arg(err);
            }
        }
    }
    if (display.isEmpty())
        display = edited ? QStringLiteral("已为你执行：%1").arg(actionSummary) : content;
    m_streamingMessageIndex = -1;
    updateStreamingMessage(messageIndex, display, actionSummary, edited);
    saveConversation();
}

namespace {
QString formatSpeechTimecode(double sec) {
    const double clamped = std::max(0.0, sec);
    const int mins = int(clamped) / 60;
    const double rem = clamped - mins * 60.0;
    return QStringLiteral("%1:%2")
        .arg(mins, 2, 10, QLatin1Char('0'))
        .arg(rem, 4, 'f', 1, QLatin1Char('0'));
}
} // namespace

int EditorAiAssistantController::selectedSpeechCutCount() const {
    int count = 0;
    for (const QVariant &v : m_speechReviewItems) {
        if (v.toMap().value(QStringLiteral("selected")).toBool())
            ++count;
    }
    return count;
}

double EditorAiAssistantController::selectedSpeechCutDuration() const {
    double total = 0.0;
    for (const QVariant &v : m_speechReviewItems) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("selected")).toBool())
            total += m.value(QStringLiteral("duration")).toDouble();
    }
    return total;
}

QString EditorAiAssistantController::computeAudioAnalysisFingerprint(double minPauseSeconds) const {
    if (!m_store)
        return {};
    const RecorderProject proj = m_store->project();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QStringLiteral("v1|minPause=%1|").arg(std::llround(std::max(0.25, minPauseSeconds) * 1000.0)).toUtf8());
    auto hashMedia = [&](const QString &tag, const QString &relPath) {
        hash.addData(tag.toUtf8());
        hash.addData(relPath.toUtf8());
        if (!relPath.isEmpty() && !m_packagePath.isEmpty()) {
            const QFileInfo fi(QDir(m_packagePath).filePath(relPath));
            if (fi.exists()) {
                hash.addData(QStringLiteral("|%1|%2|")
                                 .arg(fi.size())
                                 .arg(fi.lastModified().toMSecsSinceEpoch())
                                 .toUtf8());
            }
        }
    };
    if (proj.media) {
        hashMedia(QStringLiteral("screen:"), proj.media->screen.relativePath);
        if (proj.media->microphone)
            hashMedia(QStringLiteral("mic:"), proj.media->microphone->relativePath);
    }
    hash.addData(computeSpeechCutRevision().toUtf8());
    return QString::fromLatin1(hash.result().toHex());
}

QString EditorAiAssistantController::computeSpeechCutRevision() const {
    if (!m_store)
        return {};
    const auto &tl = m_store->project().timeline;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData("cutrev-v1|");
    if (tl.sourceSequence.segments) {
        for (const auto &seg : *tl.sourceSequence.segments) {
            hash.addData(QStringLiteral("seg:%1,%2,%3,%4|")
                             .arg(seg.id)
                             .arg(std::llround(seg.sourceStart * 1000.0))
                             .arg(std::llround((seg.sourceStart + seg.sourceDuration) * 1000.0))
                             .arg(std::llround(seg.playbackRate * 1000.0))
                             .toUtf8());
        }
    } else {
        const double totalDur = (m_owner && m_owner->playbackController())
                                    ? m_owner->playbackController()->duration()
                                    : 0.0;
        hash.addData(QStringLiteral("base:%1|").arg(std::llround(totalDur * 1000.0)).toUtf8());
    }
    for (const auto &cue : tl.subtitleCues) {
        hash.addData(QStringLiteral("sub:%1,%2,%3,%4|")
                         .arg(cue.id)
                         .arg(std::llround(cue.timing.startTime * 1000.0))
                         .arg(std::llround(cue.timing.duration * 1000.0))
                         .arg(cue.text)
                         .toUtf8());
    }
    for (const auto &ac : tl.audioClips) {
        hash.addData(QStringLiteral("aud:%1,%2,%3,%4|")
                         .arg(ac.id)
                         .arg(std::llround(ac.timing.startTime * 1000.0))
                         .arg(std::llround(ac.timing.duration * 1000.0))
                         .arg(std::llround(ac.sourceStart * 1000.0))
                         .toUtf8());
    }
    return QString::fromLatin1(hash.result().toHex());
}

void EditorAiAssistantController::scanSpeechCuts(double minPauseSeconds) {
    if (!m_store)
        return;
    const QString fp = computeAudioAnalysisFingerprint(minPauseSeconds);
    const QString cutRev = computeSpeechCutRevision();
    if (!fp.isEmpty() && fp == m_cachedAudioFingerprint && !m_cachedSpeechReviewSummary.isEmpty()) {
        m_speechReviewScanning = false;
        m_speechReviewItems = m_cachedSpeechReviewItems;
        m_scannedSpeechCutRevision = cutRev;
        m_lastAudioAnalysisReused = true;
        m_speechReviewSummary = m_cachedSpeechReviewSummary.contains(QStringLiteral("已复用上次音频分析"))
                                    ? m_cachedSpeechReviewSummary
                                    : (m_cachedSpeechReviewSummary + QStringLiteral("（已复用上次音频分析缓存）"));
        emit speechReviewChanged();
        return;
    }

    m_speechReviewScanning = true;
    m_lastAudioAnalysisReused = false;
    m_speechReviewItems.clear();
    emit speechReviewChanged();

    const RecorderProject proj = m_store->project();
    const double totalDuration =
        (m_owner && m_owner->playbackController()) ? m_owner->playbackController()->duration() : 0.0;
    const double clampedMinPause = std::max(0.25, minPauseSeconds);

    QVector<SpeechPauseCandidate> pauses;
    if (m_timeline && totalDuration > 0.0) {
        const QVector<float> peaks = m_timeline->mergedWaveformPeaks();
        if (!peaks.isEmpty())
            pauses = SpeechAnalysis::analyzePausesFromPeaks(peaks, totalDuration, clampedMinPause);
    }
    // Fallback pause detection from inter-subtitle silence gaps when waveform peaks are unavailable.
    if (pauses.isEmpty() && proj.timeline.subtitleCues.size() >= 2) {
        QVector<SubtitleCue> sorted = proj.timeline.subtitleCues;
        std::sort(sorted.begin(), sorted.end(), [](const SubtitleCue &a, const SubtitleCue &b) {
            return a.timing.startTime < b.timing.startTime;
        });
        for (int i = 0; i + 1 < sorted.size(); ++i) {
            const double gapStart = sorted[i].timing.endTime();
            const double gapEnd = sorted[i + 1].timing.startTime;
            const double gapDur = gapEnd - gapStart;
            if (gapDur >= clampedMinPause) {
                const double pad = std::min(0.12, gapDur * 0.2);
                SpeechPauseCandidate c;
                c.start = gapStart + pad;
                c.end = gapEnd - pad;
                c.duration = std::max(0.0, c.end - c.start);
                c.confidence = 0.8;
                c.rmsDb = -60.0;
                if (c.duration >= 0.2)
                    pauses.push_back(c);
            }
        }
    }

    const QVector<SpeechRepeatCandidate> repeats =
        SpeechAnalysis::detectRepeatedTakes(proj.timeline.subtitleCues);

    QVariantList items;
    int pauseIdx = 0;
    for (const auto &p : pauses) {
        ++pauseIdx;
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("pause-%1").arg(pauseIdx)},
            {QStringLiteral("kind"), QStringLiteral("pause")},
            {QStringLiteral("startTime"), p.start},
            {QStringLiteral("endTime"), p.end},
            {QStringLiteral("duration"), p.duration},
            {QStringLiteral("timecodeText"),
             QStringLiteral("%1 – %2").arg(formatSpeechTimecode(p.start), formatSpeechTimecode(p.end))},
            {QStringLiteral("title"),
             QStringLiteral("长停顿（%1s）").arg(p.duration, 0, 'f', 1)},
            {QStringLiteral("reason"),
             QStringLiteral("检测到静音气口，可剪除加速节奏")},
            {QStringLiteral("selected"), true},
            {QStringLiteral("similarity"), 0.0},
        });
    }
    int repeatIdx = 0;
    for (const auto &r : repeats) {
        ++repeatIdx;
        const double dur = std::max(0.0, r.suggestedCutEnd - r.suggestedCutStart);
        items.append(QVariantMap{
            {QStringLiteral("id"), QStringLiteral("repeat-%1").arg(repeatIdx)},
            {QStringLiteral("kind"), QStringLiteral("repeat")},
            {QStringLiteral("startTime"), r.suggestedCutStart},
            {QStringLiteral("endTime"), r.suggestedCutEnd},
            {QStringLiteral("duration"), dur},
            {QStringLiteral("timecodeText"),
             QStringLiteral("%1 – %2").arg(formatSpeechTimecode(r.suggestedCutStart),
                                           formatSpeechTimecode(r.suggestedCutEnd))},
            {QStringLiteral("title"),
             QStringLiteral("重复重录（相似度 %1%）").arg(int(std::lround(r.similarity * 100.0)))},
            {QStringLiteral("reason"),
             r.reason.isEmpty() ? QStringLiteral("疑似口误重录，建议保留后一条") : r.reason},
            {QStringLiteral("selected"), true},
            {QStringLiteral("similarity"), r.similarity},
        });
    }

    std::sort(items.begin(), items.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("startTime")).toDouble() <
               b.toMap().value(QStringLiteral("startTime")).toDouble();
    });

    m_speechReviewItems = items;
    m_speechReviewScanning = false;
    if (items.isEmpty()) {
        m_speechReviewSummary =
            QStringLiteral("未检测到明显长停顿或重复句（可先转写字幕或导入 SRT）。");
    } else {
        m_speechReviewSummary =
            QStringLiteral("已发现 %1 处停顿、%2 处重复句，可逐条预览并勾选剪除。")
                .arg(pauses.size())
                .arg(repeats.size());
        if (m_timeline) {
            QVariantList inkRanges;
            for (const QVariant &v : items) {
                const QVariantMap m = v.toMap();
                inkRanges.append(QVariantMap{
                    {QStringLiteral("startTime"), m.value(QStringLiteral("startTime")).toDouble()},
                    {QStringLiteral("endTime"), m.value(QStringLiteral("endTime")).toDouble()},
                    {QStringLiteral("track"), QStringLiteral("primary")},
                    {QStringLiteral("kind"), QStringLiteral("cut")},
                    {QStringLiteral("label"), m.value(QStringLiteral("title")).toString()},
                });
            }
            const double firstT = items.first().toMap().value(QStringLiteral("startTime")).toDouble();
            m_timeline->showAgentTimelineFeedback(
                firstT, QStringLiteral("口播精剪候选（%1 处）").arg(items.size()), inkRanges, 6000);
        }
    }
    m_cachedAudioFingerprint = fp;
    m_cachedSpeechReviewItems = m_speechReviewItems;
    m_cachedSpeechReviewSummary = m_speechReviewSummary;
    m_scannedSpeechCutRevision = cutRev;
    emit speechReviewChanged();
}

void EditorAiAssistantController::toggleSpeechReviewItem(const QString &itemId) {
    bool changedAny = false;
    for (QVariant &v : m_speechReviewItems) {
        QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() == itemId) {
            m.insert(QStringLiteral("selected"), !m.value(QStringLiteral("selected")).toBool());
            v = m;
            changedAny = true;
            break;
        }
    }
    if (changedAny)
        emit speechReviewChanged();
}

void EditorAiAssistantController::selectSpeechReviewKind(const QString &kind, bool selected) {
    bool changedAny = false;
    for (QVariant &v : m_speechReviewItems) {
        QVariantMap m = v.toMap();
        const QString itemKind = m.value(QStringLiteral("kind")).toString();
        const bool nextSelected =
            (kind == QLatin1String("none")) ? false
            : (kind == QLatin1String("all") || itemKind == kind) ? selected
                                                                 : m.value(QStringLiteral("selected")).toBool();
        if (m.value(QStringLiteral("selected")).toBool() != nextSelected) {
            m.insert(QStringLiteral("selected"), nextSelected);
            v = m;
            changedAny = true;
        }
    }
    if (changedAny)
        emit speechReviewChanged();
}

void EditorAiAssistantController::previewSpeechReviewItem(const QString &itemId) {
    for (const QVariant &v : m_speechReviewItems) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() != itemId)
            continue;
        const double startTime = m.value(QStringLiteral("startTime")).toDouble();
        const double endTime = m.value(QStringLiteral("endTime")).toDouble();
        const double seekTo = std::max(0.0, startTime - 0.35);
        if (m_playback)
            m_playback->seek(seekTo, true);
        else if (m_owner && m_owner->playbackController())
            m_owner->playbackController()->seek(seekTo, true);
        if (m_timeline) {
            const QVariantList ink{
                QVariantMap{
                    {QStringLiteral("startTime"), startTime},
                    {QStringLiteral("endTime"), endTime},
                    {QStringLiteral("track"), QStringLiteral("primary")},
                    {QStringLiteral("kind"), QStringLiteral("cut")},
                    {QStringLiteral("label"), m.value(QStringLiteral("title")).toString()},
                },
            };
            m_timeline->showAgentTimelineFeedback(
                startTime, QStringLiteral("预览候选：%1").arg(m.value(QStringLiteral("title")).toString()),
                ink, 5000);
        }
        break;
    }
}

void EditorAiAssistantController::applySelectedSpeechCuts() {
    if (!m_store || !m_bridge)
        return;
    // Cut-revision conflict safety: only reject if primary segments/subtitles/audio timing
    // diverged since the scan; unrelated visual edits (canvas, zoom, 3D, optics) are safe.
    if (!m_scannedSpeechCutRevision.isEmpty() &&
        computeSpeechCutRevision() != m_scannedSpeechCutRevision) {
        m_speechReviewSummary =
            QStringLiteral("主轨片段或字幕在扫描后已变化，请重新扫描口播精剪候选。");
        emit speechReviewChanged();
        return;
    }
    QJsonArray ranges;
    for (const QVariant &v : m_speechReviewItems) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("selected")).toBool()) {
            ranges.append(QJsonObject{
                {QStringLiteral("startTime"), m.value(QStringLiteral("startTime")).toDouble()},
                {QStringLiteral("endTime"), m.value(QStringLiteral("endTime")).toDouble()},
            });
        }
    }
    if (ranges.isEmpty())
        return;
    const QJsonArray actions{
        QJsonObject{
            {QStringLiteral("type"), QStringLiteral("cutTimeline")},
            {QStringLiteral("ranges"), ranges},
        },
    };
    const QJsonObject res = m_bridge->executeActions(actions, QStringLiteral("口播精剪"));
    if (res.value(QStringLiteral("ok")).toBool()) {
        m_lastEditCanUndo = m_store->canUndo();
        m_lastAiEditRevision = m_store->revision();
        m_speechReviewItems.clear();
        m_cachedAudioFingerprint.clear();
        m_cachedSpeechReviewItems.clear();
        m_cachedSpeechReviewSummary.clear();
        m_scannedSpeechCutRevision.clear();
        m_speechReviewSummary =
            QStringLiteral("已剪除 %1 处候选片段（可一键撤销）。").arg(ranges.size());
        emit speechReviewChanged();
        emit stateChanged();
    } else {
        const QString err = res.value(QStringLiteral("error")).toString();
        m_speechReviewSummary =
            err.isEmpty() ? QStringLiteral("无法应用剪除，请检查主轨是否已锁定。") : err;
        emit speechReviewChanged();
    }
}

QString EditorAiAssistantController::resolveLocalFilePath(const QString &rawPath) const {
    QString cleaned = rawPath.trimmed();
    while (cleaned.startsWith(QLatin1Char('`')) || cleaned.startsWith(QLatin1Char('"')) ||
           cleaned.startsWith(QLatin1Char('\''))) {
        cleaned.remove(0, 1);
    }
    while (cleaned.endsWith(QLatin1Char('`')) || cleaned.endsWith(QLatin1Char('"')) ||
           cleaned.endsWith(QLatin1Char('\'')) || cleaned.endsWith(QLatin1Char('.')) ||
           cleaned.endsWith(QLatin1Char(',')) || cleaned.endsWith(QLatin1Char(';')) ||
           cleaned.endsWith(QLatin1Char(')'))) {
        cleaned.chop(1);
    }
    if (cleaned.startsWith(QLatin1String("file:///"), Qt::CaseInsensitive))
        cleaned = QUrl(cleaned).toLocalFile();
    if (cleaned.isEmpty())
        return {};
    const QFileInfo direct(cleaned);
    if (direct.isAbsolute())
        return QDir::cleanPath(direct.absoluteFilePath());
    if (!m_packagePath.isEmpty())
        return QDir::cleanPath(QDir(m_packagePath).filePath(cleaned));
    return QDir::cleanPath(cleaned);
}

QVariantList EditorAiAssistantController::extractLocalFileLinks(const QString &text) const {
    QVariantList out;
    if (text.isEmpty())
        return out;
    QSet<QString> seen;
    auto pushCandidate = [&](const QString &raw, bool requireExistsIfRelative) {
        const QString resolved = resolveLocalFilePath(raw);
        if (resolved.isEmpty())
            return;
        const QFileInfo fi(resolved);
        const bool exists = fi.exists();
        if (requireExistsIfRelative && !exists)
            return;
        const QString native = QDir::toNativeSeparators(resolved);
        const QString normKey = native.toLower();
        if (seen.contains(normKey))
            return;
        seen.insert(normKey);
        const QString label = fi.fileName().isEmpty() ? native : fi.fileName();
        out.append(QVariantMap{
            {QStringLiteral("label"), label},
            {QStringLiteral("path"), native},
            {QStringLiteral("exists"), exists},
        });
    };

    // 1. Windows absolute paths (e.g. C:\Users\...\video.mp4 or D:/exports/out.png)
    static const QRegularExpression kWinPathRe(
        QStringLiteral("(?<![A-Za-z0-9_])([A-Za-z]:[\\\\/][^\\s\"'`<>|()\\[\\]{}，。；：！？]+\\.[A-Za-z0-9]{1,8})"));
    auto itWin = kWinPathRe.globalMatch(text);
    while (itWin.hasNext()) {
        pushCandidate(itWin.next().captured(1), false);
    }

    // 2. Project-relative paths (e.g. media/screen.mp4, recovery/agent-snapshot.png, project.json)
    if (!m_packagePath.isEmpty()) {
        static const QRegularExpression kRelPathRe(
            QStringLiteral("(?<![A-Za-z0-9_:/\\\\])((?:[A-Za-z0-9_.\\-]+/)+[A-Za-z0-9_.\\-]+\\.[A-Za-z0-9]{1,8}|[A-Za-z0-9_.\\-]+\\.(?:mp4|mov|m4a|wav|png|jpg|jpeg|srt|json|html|dogsc))(?![A-Za-z0-9_])"),
            QRegularExpression::CaseInsensitiveOption);
        auto itRel = kRelPathRe.globalMatch(text);
        while (itRel.hasNext()) {
            const QString cand = itRel.next().captured(1);
            const bool knownSubdir = cand.startsWith(QLatin1String("media/"), Qt::CaseInsensitive) ||
                                     cand.startsWith(QLatin1String("recovery/"), Qt::CaseInsensitive) ||
                                     cand.startsWith(QLatin1String("exports/"), Qt::CaseInsensitive) ||
                                     cand.startsWith(QLatin1String("subtitles/"), Qt::CaseInsensitive);
            pushCandidate(cand, !knownSubdir);
        }
    }
    return out;
}

bool EditorAiAssistantController::openLocalFile(const QString &path) const {
    const QString resolved = resolveLocalFilePath(path);
    if (resolved.isEmpty() || !QFileInfo::exists(resolved))
        return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(resolved));
}

bool EditorAiAssistantController::revealLocalFile(const QString &path) const {
    const QString resolved = resolveLocalFilePath(path);
    if (resolved.isEmpty())
        return false;
    const QString native = QDir::toNativeSeparators(resolved);
    if (QFileInfo::exists(resolved)) {
#ifdef Q_OS_WIN
        PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(reinterpret_cast<LPCWSTR>(native.utf16()));
        if (pidl) {
            const HRESULT hr = SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
            CoTaskMemFree(pidl);
            if (SUCCEEDED(hr))
                return true;
        }
        return QDesktopServices::openUrl(
            QUrl::fromLocalFile(QFileInfo(resolved).dir().absolutePath()));
#else
        return QDesktopServices::openUrl(
            QUrl::fromLocalFile(QFileInfo(resolved).dir().absolutePath()));
#endif
    }
    const QString parentDir = QFileInfo(resolved).dir().absolutePath();
    if (QDir(parentDir).exists())
        return QDesktopServices::openUrl(QUrl::fromLocalFile(parentDir));
    return false;
}

bool EditorAiAssistantController::copyLocalFilePath(const QString &path) const {
    const QString resolved = resolveLocalFilePath(path);
    if (resolved.isEmpty())
        return false;
    if (auto *cb = QGuiApplication::clipboard()) {
        cb->setText(QDir::toNativeSeparators(resolved));
        return true;
    }
    return false;
}

void EditorAiAssistantController::transcribeProjectSpeechUrl(const QUrl &srtUrl) {
    transcribeProjectSpeech(srtUrl.isLocalFile() ? srtUrl.toLocalFile() : srtUrl.toString());
}

void EditorAiAssistantController::finishSpeechTranscription(
    quint64 expectedGeneration, const QString &expectedPackagePath,
    const QVector<SubtitleCue> &rawCues, const QString &err, bool alreadyAligned) {
    if (m_sessionGeneration != expectedGeneration || !m_store ||
        m_packagePath != expectedPackagePath) {
        return;
    }
    m_transcribingSpeech = false;
    if (!err.isEmpty()) {
        m_speechReviewSummary = err;
        emit speechReviewChanged();
        return;
    }
    const RecorderProject currentProj = m_store->project();
    const QVector<SubtitleCue> merged =
        alreadyAligned
            ? rawCues
            : SpeechAnalysis::alignSubtitlesPreservingEdits(currentProj.timeline.subtitleCues,
                                                            rawCues);
    if (merged.isEmpty()) {
        m_speechReviewSummary = QStringLiteral("未解析到有效字幕条目。");
        emit speechReviewChanged();
        return;
    }
    ProjectTimeline updatedTimeline = currentProj.timeline;
    updatedTimeline.subtitleCues = merged;
    m_store->replaceTimeline(updatedTimeline, QStringLiteral("导入/转写字幕"));
    m_lastEditCanUndo = m_store->canUndo();
    m_lastAiEditRevision = m_store->revision();
    m_speechReviewSummary =
        QStringLiteral("已同步 %1 条字幕（保留已手动编辑条目）。").arg(merged.size());
    emit stateChanged();
    emit speechReviewChanged();
}

void EditorAiAssistantController::transcribeProjectSpeech(const QString &optionalSrtPath) {
    if (!m_store || m_transcribingSpeech)
        return;
    m_transcribingSpeech = true;
    emit speechReviewChanged();

    QString localPath = optionalSrtPath.trimmed();
    if (localPath.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        localPath = QUrl(localPath).toLocalFile();

    const quint64 expectedGen = m_sessionGeneration;
    const QString expectedPkg = m_packagePath;
    const RecorderProject proj = m_store->project();

    if (!localPath.isEmpty()) {
        QString err;
        const QVector<SubtitleCue> merged =
            WindowsSpeechTranscriber::importSrtFile(localPath, proj.timeline.subtitleCues, &err);
        finishSpeechTranscription(expectedGen, expectedPkg, merged, err, /*alreadyAligned=*/true);
        return;
    }

    const AsrAvailability asr = WindowsSpeechTranscriber::probeAvailability(m_preferences);
    QString audioPath;
    if (proj.media && proj.media->microphone && !proj.media->microphone->relativePath.isEmpty())
        audioPath = QDir(m_packagePath).filePath(proj.media->microphone->relativePath);
    if ((audioPath.isEmpty() || !QFileInfo::exists(audioPath)) && proj.media)
        audioPath = QDir(m_packagePath).filePath(proj.media->screen.relativePath);
    if (!QFileInfo::exists(audioPath)) {
        finishSpeechTranscription(expectedGen, expectedPkg, {},
                                  QStringLiteral("未找到可转写的音频或录屏素材文件。"), true);
        return;
    }

    QPointer<EditorAiAssistantController> weak(this);
    if (asr.effectiveBackend == QLatin1String("whisperApi") && m_preferences) {
        const QString baseUrl = m_preferences->asrApiUrl().isEmpty()
                                    ? m_preferences->aiApiBaseUrl()
                                    : m_preferences->asrApiUrl();
        WindowsSpeechTranscriber::transcribeWithWhisperApiAsync(
            &m_nam, audioPath, baseUrl, m_preferences->aiApiKey(), m_preferences->asrModel(), {},
            [weak, expectedGen, expectedPkg](QVector<SubtitleCue> raw, QString apiErr) {
                if (!weak)
                    return;
                weak->finishSpeechTranscription(expectedGen, expectedPkg, raw, apiErr,
                                                /*alreadyAligned=*/false);
            });
        return;
    }

    if (asr.effectiveBackend == QLatin1String("whisperCli") && !asr.whisperCliPath.isEmpty()) {
        struct CliTranscribeResult {
            QVector<SubtitleCue> cues;
            QString error;
        };
        const QString cliPathCopy = asr.whisperCliPath;
        auto *watcher = new QFutureWatcher<CliTranscribeResult>(this);
        connect(watcher, &QFutureWatcher<CliTranscribeResult>::finished, this,
                [weak, watcher, expectedGen, expectedPkg] {
                    const CliTranscribeResult res = watcher->result();
                    watcher->deleteLater();
                    if (!weak)
                        return;
                    weak->finishSpeechTranscription(expectedGen, expectedPkg, res.cues, res.error,
                                                    /*alreadyAligned=*/false);
                });
        watcher->setFuture(QtConcurrent::run([audioPath, cliPathCopy]() -> CliTranscribeResult {
            CliTranscribeResult out;
            try {
                out.cues = WindowsSpeechTranscriber::transcribeWithWhisperCli(
                    audioPath, cliPathCopy, {}, {}, &out.error);
            } catch (const std::exception &e) {
                out.error = QStringLiteral("本地 Whisper CLI 转写异常：%1")
                                .arg(QString::fromUtf8(e.what()));
            } catch (...) {
                out.error = QStringLiteral("本地 Whisper CLI 转写发生未知异常。");
            }
            return out;
        }));
        return;
    }

    finishSpeechTranscription(
        expectedGen, expectedPkg, {},
        QStringLiteral(
            "未配置语音转写服务：可在「设置 → AI」配置 Whisper API / whisper-cli，或直接点击「导入 SRT」。"),
        true);
}

} // namespace dogsc
