#pragma once
#include "core/ProjectTimeline.h"
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <functional>

class QNetworkAccessManager;

namespace dogsc {

class AppPreferences;

struct AsrAvailability {
    bool whisperCliDetected = false;
    QString whisperCliPath;
    bool whisperApiConfigured = false;
    QString effectiveBackend = QStringLiteral("acousticOnly"); // whisperCli | whisperApi | acousticOnly
    QString badgeLabel = QStringLiteral("纯本地声学");
    QJsonObject toJson() const;
};

class WindowsSpeechTranscriber {
  public:
    // Auto-detects user-installed whisper-cli / whisper / faster-whisper without bundling binaries.
    static QString detectWhisperCli(const QString &configuredPath = {});

    // Inspects current ASR capabilities from preferences + PATH.
    static AsrAvailability probeAvailability(const AppPreferences *preferences);

    // Imports a local .srt file and aligns it while preserving manually edited cues.
    static QVector<SubtitleCue> importSrtFile(const QString &srtPath,
                                              const QVector<SubtitleCue> &existingCues,
                                              QString *errorOut = nullptr);

    // Runs a user-installed local whisper-cli / faster-whisper binary to transcribe audio to cues.
    static QVector<SubtitleCue> transcribeWithWhisperCli(const QString &audioPath,
                                                         const QString &cliPath,
                                                         const QString &modelPath = {},
                                                         const QString &language = {},
                                                         QString *errorOut = nullptr,
                                                         int timeoutMs = 120000);

    // Calls an OpenAI-compatible /audio/transcriptions endpoint (response_format=srt).
    static QVector<SubtitleCue> transcribeWithWhisperApi(const QString &audioPath,
                                                         const QString &baseUrl,
                                                         const QString &apiKey,
                                                         const QString &model = QStringLiteral("whisper-1"),
                                                         const QString &language = {},
                                                         QString *errorOut = nullptr,
                                                         int timeoutMs = 45000);

    // Non-blocking async variant using caller-owned QNetworkAccessManager (zero nested QEventLoop).
    static void transcribeWithWhisperApiAsync(
        QNetworkAccessManager *nam, const QString &audioPath, const QString &baseUrl,
        const QString &apiKey, const QString &model, const QString &language,
        std::function<void(QVector<SubtitleCue>, QString)> callback, int timeoutMs = 45000);
};

} // namespace dogsc
