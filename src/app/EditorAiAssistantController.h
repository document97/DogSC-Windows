// In-editor AI Editing Assistant controller: per-project persistent chat,
// OpenAI-compatible remote LLM client + built-in local smart intent engine,
// and direct integration with EditorAgentBridge for undoable timeline edits.
// Ports DogSCApp/AgentChat.swift, AgentConversationPersistence.swift,
// and EditorAIInspector.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorAgentBridge.h"
#include "editor/AppPreferences.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QUrl>
#include <QVariantList>

namespace dogsc {

class EditorWindowController;

class EditorAiAssistantController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool panelVisible READ panelVisible WRITE setPanelVisible NOTIFY panelVisibleChanged)
    Q_PROPERTY(bool busy READ isBusy NOTIFY stateChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(bool hasApiConfigured READ hasApiConfigured NOTIFY stateChanged)
    Q_PROPERTY(bool canUndoLastEdit READ canUndoLastEdit NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(bool bridgeRunning READ bridgeRunning NOTIFY bridgeChanged)
    Q_PROPERTY(int bridgePort READ bridgePort NOTIFY bridgeChanged)
    Q_PROPERTY(QString bridgeEndpoint READ bridgeEndpoint NOTIFY bridgeChanged)
    Q_PROPERTY(QString bridgeToken READ bridgeToken NOTIFY bridgeChanged)
    Q_PROPERTY(QString bridgeDiscoveryPath READ bridgeDiscoveryPath NOTIFY bridgeChanged)
    Q_PROPERTY(QString provider READ provider WRITE setProvider NOTIFY stateChanged)
    Q_PROPERTY(bool claudeAvailable READ claudeAvailable NOTIFY stateChanged)
    Q_PROPERTY(bool codexAvailable READ codexAvailable NOTIFY stateChanged)
    Q_PROPERTY(bool antigravityAvailable READ antigravityAvailable NOTIFY stateChanged)
    Q_PROPERTY(QString cliUpdateState READ cliUpdateState NOTIFY cliUpdateChanged)
    Q_PROPERTY(QString cliUpdateMessage READ cliUpdateMessage NOTIFY cliUpdateChanged)
    Q_PROPERTY(QString cliPath READ cliPath CONSTANT)
    Q_PROPERTY(QVariantList turnProgressSteps READ turnProgressSteps NOTIFY turnProgressChanged)
    Q_PROPERTY(QString asrAvailabilityBadge READ asrAvailabilityBadge NOTIFY stateChanged)
    Q_PROPERTY(QVariantList speechReviewItems READ speechReviewItems NOTIFY speechReviewChanged)
    Q_PROPERTY(bool speechReviewScanning READ speechReviewScanning NOTIFY speechReviewChanged)
    Q_PROPERTY(bool transcribingSpeech READ transcribingSpeech NOTIFY speechReviewChanged)
    Q_PROPERTY(QString speechReviewSummary READ speechReviewSummary NOTIFY speechReviewChanged)
    Q_PROPERTY(int selectedSpeechCutCount READ selectedSpeechCutCount NOTIFY speechReviewChanged)
    Q_PROPERTY(double selectedSpeechCutDuration READ selectedSpeechCutDuration NOTIFY speechReviewChanged)
    Q_PROPERTY(bool lastAudioAnalysisReused READ lastAudioAnalysisReused NOTIFY speechReviewChanged)

  public:
    EditorAiAssistantController(EditorWindowController *owner, AppPreferences *preferences,
                                QObject *parent = nullptr);
    ~EditorAiAssistantController() override;

    void bind(EditorStore *store, EditorMediaSession *media, EditorPlaybackController *playback,
              EditorTimelineController *timeline, const QString &packagePath);
    void unbind();

    EditorAgentBridge *bridge() const {
        return m_bridge.get();
    }

    bool panelVisible() const {
        return m_panelVisible;
    }
    void setPanelVisible(bool visible);
    bool isBusy() const {
        return m_activeReply != nullptr ||
               (m_cliProcess != nullptr && m_cliProcess->state() != QProcess::NotRunning);
    }
    QString provider() const;
    void setProvider(const QString &provider);
    bool claudeAvailable() const;
    bool codexAvailable() const;
    bool antigravityAvailable() const;
    QString cliUpdateState() const {
        return m_cliUpdateState;
    }
    QString cliUpdateMessage() const {
        return m_cliUpdateMessage;
    }
    QString cliPath() const;
    using CliUpdateRunner = std::function<void(
        const QString &provider, std::function<void(const QString &state, const QString &message)>)>;
    CliUpdateRunner cliUpdateRunner;
    QVariantList messages() const {
        return m_messages;
    }
    QVariantList turnProgressSteps() const {
        return m_turnProgressSteps;
    }
    QString asrAvailabilityBadge() const;
    QVariantList speechReviewItems() const {
        return m_speechReviewItems;
    }
    bool speechReviewScanning() const {
        return m_speechReviewScanning;
    }
    bool transcribingSpeech() const {
        return m_transcribingSpeech;
    }
    QString speechReviewSummary() const {
        return m_speechReviewSummary;
    }
    int selectedSpeechCutCount() const;
    double selectedSpeechCutDuration() const;
    bool lastAudioAnalysisReused() const {
        return m_lastAudioAnalysisReused;
    }
    bool hasApiConfigured() const;
    bool canUndoLastEdit() const {
        return m_lastEditCanUndo && m_store && m_store->canUndo() &&
               m_lastAiEditRevision.has_value() && m_store->revision() == *m_lastAiEditRevision;
    }
    QString statusText() const;
    bool bridgeRunning() const {
        return m_bridge && m_bridge->isRunning();
    }
    int bridgePort() const {
        return m_bridge ? m_bridge->port() : 0;
    }
    QString bridgeEndpoint() const {
        return m_bridge ? m_bridge->endpointUrl() : QString{};
    }
    QString bridgeToken() const {
        return m_bridge ? m_bridge->token() : QString{};
    }
    QString bridgeDiscoveryPath() const {
        return m_bridge ? m_bridge->discoveryFilePath() : QString{};
    }

    Q_INVOKABLE void togglePanel();
    Q_INVOKABLE void sendPrompt(const QString &prompt);
    Q_INVOKABLE void cancelRequest();
    Q_INVOKABLE void clearConversation();
    Q_INVOKABLE void undoLastAiEdit();
    Q_INVOKABLE void copyBridgeInfo();
    Q_INVOKABLE void checkCliUpdate(const QString &providerId = QString());
    Q_INVOKABLE void refreshCliAvailability();
    Q_INVOKABLE void clearTurnProgress();
    Q_INVOKABLE void scanSpeechCuts(double minPauseSeconds = 0.6);
    Q_INVOKABLE void toggleSpeechReviewItem(const QString &itemId);
    Q_INVOKABLE void selectSpeechReviewKind(const QString &kind, bool selected);
    Q_INVOKABLE void previewSpeechReviewItem(const QString &itemId);
    Q_INVOKABLE void applySelectedSpeechCuts();
    Q_INVOKABLE void transcribeProjectSpeech(const QString &optionalSrtPath = QString());
    Q_INVOKABLE void transcribeProjectSpeechUrl(const QUrl &srtUrl);
    Q_INVOKABLE QVariantList extractLocalFileLinks(const QString &text) const;
    Q_INVOKABLE bool openLocalFile(const QString &path) const;
    Q_INVOKABLE bool revealLocalFile(const QString &path) const;
    Q_INVOKABLE bool copyLocalFilePath(const QString &path) const;

  signals:
    void panelVisibleChanged();
    void messagesChanged();
    void stateChanged();
    void bridgeChanged();
    void cliUpdateChanged();
    void turnProgressChanged();
    void speechReviewChanged();

  private:
    QString conversationFilePath() const;
    QString computeAudioAnalysisFingerprint(double minPauseSeconds) const;
    QString computeSpeechCutRevision() const;
    QString resolveLocalFilePath(const QString &rawPath) const;
    void loadConversation();
    void saveConversation() const;
    void appendMessage(const QString &role, const QString &text,
                       const QString &actionSummary = QString{}, bool edited = false);
    void updateStreamingMessage(int index, const QString &text,
                                const QString &actionSummary = QString{}, bool edited = false);
    void setTurnStep(const QString &id, const QString &title, const QString &detail,
                     const QString &state);
    void sendRemoteCompletion(const QString &prompt, int turnIndex = 0,
                              const QString &extraToolContext = QString{});
    void sendCliPrompt(const QString &prompt);
    void handleLocalSmartCommand(const QString &prompt);
    void handleRemoteReply(const QString &content, int messageIndex, int turnIndex);
    void syncBridgeWithPreferences();
    void finishSpeechTranscription(quint64 expectedGeneration, const QString &expectedPackagePath,
                                   const QVector<SubtitleCue> &rawCues, const QString &err,
                                   bool alreadyAligned);

    QPointer<EditorWindowController> m_owner;
    QPointer<AppPreferences> m_preferences;
    QPointer<EditorStore> m_store;
    QPointer<EditorPlaybackController> m_playback;
    QPointer<EditorTimelineController> m_timeline;
    QString m_packagePath;
    quint64 m_sessionGeneration = 0;
    std::unique_ptr<EditorAgentBridge> m_bridge;
    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_activeReply;
    QPointer<QProcess> m_cliProcess;
    QPointer<QProcess> m_cliUpdateProcess;
    quint64 m_cliUpdateGeneration = 0;
    QByteArray m_sseBuffer;
    QByteArray m_rawResponse;
    QString m_streamingContent;
    int m_streamingMessageIndex = -1;
    int m_remoteTurnIndex = 0;
    QString m_lastUserPrompt;

    bool m_panelVisible = false;
    bool m_lastEditCanUndo = false;
    std::optional<quint64> m_lastAiEditRevision;
    QMetaObject::Connection m_storeHistoryConnection;
    QString m_transientStatus;
    QString m_cliUpdateState = QStringLiteral("idle");
    QString m_cliUpdateMessage;
    QVariantList m_messages;
    QVariantList m_turnProgressSteps;
    QVariantList m_speechReviewItems;
    bool m_speechReviewScanning = false;
    bool m_transcribingSpeech = false;
    QString m_speechReviewSummary;
    QString m_cachedAudioFingerprint;
    QVariantList m_cachedSpeechReviewItems;
    QString m_cachedSpeechReviewSummary;
    QString m_scannedSpeechCutRevision;
    bool m_lastAudioAnalysisReused = false;
};

} // namespace dogsc
