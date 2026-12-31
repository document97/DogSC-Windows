// DogSCApp/ProjectStore.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/ProjectValidator.h"
#include <QHash>
#include <QLockFile>
#include <QMutex>
#include <QSet>
#include <QSettings>
#include <chrono>
#include <functional>
#include <memory>
namespace dogsc {
struct RecordingSession {
    QString packagePath;
    explicit RecordingSession(QString path);
    QString screenRecordingPath() const;
    QString deviceRecordingPath() const;
    QString cameraRecordingPath() const;
    QString microphoneRecordingPath() const;
    QString pointerEventsPath() const;
    QString recoveryManifestPath() const;
    QString recordingDiagnosticsPath() const;
    QString recordingPath(const QString &relativePath) const;
};
struct ImportedProjectAsset {
    QString relativePath, path;
};
struct ProjectLoadResult {
    RecorderProject project;
    RecordingSession session;
    bool recoveredFromPreviousRevision = false;
};
struct RecoveryManifestInfo {
    QString state, updatedAt, screenFile;
    qint64 fileSize = 0;
    // Diagnostics are strictly schema-checked and retained verbatim. Native
    // capture writers will populate their typed counterparts during integration.
    std::optional<QJsonObject> cameraDiagnostics, systemAudioDiagnostics, microphoneDiagnostics,
        performanceSummary;
    std::optional<QString> performanceDiagnosticsFile;
};
class ProjectStore {
  public:
    static bool replaceFileAtomically(const QString &sourcePath, const QString &destinationPath,
                                      QString *errorMessage = nullptr);
    static std::unique_ptr<QLockFile> acquirePackageLock(const QString &packagePath,
                                                         int timeoutMs = 100,
                                                         QString *errorMessage = nullptr);
    static void waitForPendingStaging(std::chrono::milliseconds timeout = std::chrono::seconds(2));
    static RecordingSession createSession(const QString &workingFolder, QString preferredTitle = {},
                                          QDateTime createdAt = QDateTime::currentDateTime());
    static QString automaticSaveDestination(const QString &savedFolder, const RecorderProject &,
                                            const RecordingSession &);
    static RecordingSession moveSession(const RecordingSession &, QString destination);
    static QString stageProject(const RecorderProject &, const RecordingSession &);
    static void commitStagedProject(const QString &, const RecordingSession &);
    static void discardStagedProject(const QString &) noexcept;
    static void saveProject(const RecorderProject &, const RecordingSession &);
    static ProjectLoadResult loadProject(const QString &packagePath);
    static bool isWorkingProject(const QString &packagePath, const QString &workingFolder);
    static std::optional<RecoveryManifestInfo> recoveryManifest(const QString &packagePath);
    static bool isRecoverableProject(const QString &packagePath);
    static QString resolve(const QString &relativePath, const RecordingSession &);
    static QString relocatedRelativePath(const QString &stalePath, const RecordingSession &,
                                         const QStringList &allowedDirectories);
    static ImportedProjectAsset importAsset(const QString &sourcePath, const QString &prefix,
                                            const RecordingSession &);
    static ImportedProjectAsset importOverlay(const QByteArray &, QString extension,
                                              const RecordingSession &);
    static void discardImportedAsset(const ImportedProjectAsset &, const RecordingSession &);
    static void savePointerEvents(
        const QVector<PointerEvent> &, const RecordingSession &,
        const std::function<bool()> &cancelled = [] { return false; });
    static QVector<PointerEvent> loadPointerEvents(const RecordingSession &);
    static QVector<PointerEvent> loadPointerEvents(const RecorderProject &,
                                                   const RecordingSession &);
    static QString sanitizedPackageBaseName(QString title);
};
struct ProjectSaveReceipt {
    qint64 committedRevision = -1;
    bool didWrite = false;
};
struct ProjectMoveReceipt {
    RecordingSession session;
    ProjectSaveReceipt save;
};
// Worker API: staging and its finite timeout run outside the publication lock.
// The GUI submits these calls to its worker pool; it never waits on the GUI thread.
class ProjectRepository {
  public:
    using Stage = std::function<QString(const RecorderProject &, const RecordingSession &)>;
    explicit ProjectRepository(Stage stage = ProjectStore::stageProject,
                               std::chrono::milliseconds timeout = std::chrono::seconds(10));
    std::optional<ProjectSaveReceipt> save(const RecorderProject &, const RecordingSession &,
                                           const QUuid &epoch, qint64 revision);
    std::optional<ProjectSaveReceipt> flush(const RecorderProject &, const RecordingSession &,
                                            const QUuid &epoch, qint64 revision);
    ProjectMoveReceipt flushAndMove(const RecorderProject &, const RecordingSession &,
                                    const QUuid &epoch, qint64 revision, QString destination);
    void invalidate(const QUuid &epoch);

  private:
    struct StageLocation {
        QMutex mutex;
        QString path;
        explicit StageLocation(QString value) : path(std::move(value)) {}
    };
    struct EpochState {
        QString packagePath;
        QSet<QString> knownPaths;
        qint64 revision = -1;
        std::shared_ptr<StageLocation> stagingLocation;
    };
    Stage m_stage;
    std::chrono::milliseconds m_timeout;
    QMutex m_mutex;
    QHash<QUuid, EpochState> m_epochs;
    QSet<QUuid> m_invalidated;
    QVector<QUuid> m_invalidatedOrder;
    std::optional<ProjectSaveReceipt> persist(const RecorderProject &, const RecordingSession &,
                                              const QUuid &, qint64, const QString *moveDestination,
                                              RecordingSession *moved);
};
// "屏幕 · 2026-11-01 09-30-00": the automatic title of a new recording.
namespace RecordingProjectNaming {
QString title(const CaptureConfiguration &, const QDateTime &createdAt);
bool isAutomaticTitle(const QString &title, const CaptureConfiguration &, const QDateTime &createdAt);
} // namespace RecordingProjectNaming
} // namespace dogsc
