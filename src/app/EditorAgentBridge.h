// Localhost-only HTTP JSON bridge so external AI agents (Claude Code, Codex,
// Antigravity CLI, MCP) and the built-in AI assistant can inspect and edit
// the open DogSC project safely on the Qt main thread with full Undo/Redo.
// Ports DogSCApp/AgentBridgeServer.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorTimelineController.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/EditorStore.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpServer>

#include <functional>

namespace dogsc {

class AppShell;
class EditorWindowController;
class RecorderModel;

class EditorAgentBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ isRunning NOTIFY stateChanged)
    Q_PROPERTY(int port READ port NOTIFY stateChanged)
    Q_PROPERTY(QString token READ token CONSTANT)
    Q_PROPERTY(QString endpointUrl READ endpointUrl NOTIFY stateChanged)
    Q_PROPERTY(QString discoveryFilePath READ discoveryFilePath NOTIFY stateChanged)

  public:
    explicit EditorAgentBridge(EditorWindowController *owner, QObject *parent = nullptr);
    ~EditorAgentBridge() override;

    void setApplicationServices(AppShell *appShell, RecorderModel *recorder,
                                std::function<void()> activateAppCallback = {});
    void bind(EditorStore *store, EditorMediaSession *media, EditorPlaybackController *playback,
              EditorTimelineController *timeline, const QString &packagePath);
    void unbind();

    bool start(quint16 preferredPort = 0);
    void stop();
    void setDiscoveryFileOverride(const QString &path) {
        m_discoveryOverride = path;
    }

    bool isRunning() const {
        return m_server && m_server->isListening();
    }
    int port() const {
        return isRunning() ? int(m_server->serverPort()) : 0;
    }
    QString token() const {
        return m_token;
    }
    QString endpointUrl() const {
        return isRunning() ? QStringLiteral("http://127.0.0.1:%1").arg(port()) : QString{};
    }
    QString discoveryFilePath() const;

    QJsonObject appStatusJson() const;
    QJsonObject projectListJson() const;
    QJsonObject recordingStatusJson() const;
    QJsonObject exportStatusJson() const;
    QJsonObject projectSummaryJson() const;
    QJsonObject timelineSnapshotJson() const;
    QJsonObject analyzePauseGroupsJson(double minPauseDuration = 0.6) const;
    QJsonObject executeActions(const QJsonArray &actions,
                               const QString &undoLabel = QStringLiteral("AI 编辑"));

    static QStringList allowedTemplateNames();
    static QString resolveAgentTemplatePath(const QString &fileName);

  signals:
    void stateChanged();
    void activityLogged(const QString &summary);

  private:
    void handleIncomingConnection();
    void processHttpRequest(QTcpSocket *socket, const QByteArray &raw);
    void writeJsonResponse(QTcpSocket *socket, int statusCode, const QString &statusText,
                           const QJsonObject &body);
    void writeDiscoveryFile();
    void removeDiscoveryFile();
    QJsonObject applySingleAction(const QJsonObject &action, RecorderProject &working,
                                  QStringList &notes, bool &needsSeek, double &seekTarget,
                                  QVariantList &inkRanges, double &inspectionTime);

    QPointer<EditorWindowController> m_owner;
    QPointer<AppShell> m_appShell;
    QPointer<RecorderModel> m_recorder;
    std::function<void()> m_activateAppCallback;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_media;
    QPointer<EditorPlaybackController> m_playback;
    QPointer<EditorTimelineController> m_timeline;
    QString m_packagePath;
    QString m_discoveryOverride;
    QString m_token;
    QString m_activeExportId;
    std::unique_ptr<QTcpServer> m_server;
    QNetworkAccessManager m_nam;
    quint64 m_bindGeneration = 0;
};

} // namespace dogsc
