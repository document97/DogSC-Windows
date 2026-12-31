// Media Library & Multi-Recording Timeline controller (Batch C).
// Ports DogSCApp/EditorLibraryPanel.swift and RecorderCore/RecordingSourceEditing.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/EditorStore.h"
#include "storage/ProjectMediaExchange.h"
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>
#include <deque>
#include <functional>

namespace dogsc {
class EditorTimelineController;

class EditorLibraryController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool panelVisible READ panelVisible WRITE setPanelVisible NOTIFY stateChanged)
    Q_PROPERTY(bool isImporting READ isImporting NOTIFY stateChanged)
    Q_PROPERTY(QVariantList recordingSources READ recordingSources NOTIFY libraryChanged)
    Q_PROPERTY(QVariantList mediaFolders READ mediaFolders NOTIFY libraryChanged)
    Q_PROPERTY(QString activeFolderId READ activeFolderId WRITE setActiveFolderId NOTIFY libraryChanged)
    Q_PROPERTY(QVariantList mediaAssets READ mediaAssets NOTIFY libraryChanged)
    Q_PROPERTY(QVariantList recentRecordings READ recentRecordings NOTIFY recentRecordingsChanged)
    Q_PROPERTY(int recordingSourceCount READ recordingSourceCount NOTIFY libraryChanged)
    Q_PROPERTY(int mediaAssetCount READ mediaAssetCount NOTIFY libraryChanged)
    Q_PROPERTY(QString highlightedAssetId READ highlightedAssetId NOTIFY libraryChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY libraryChanged)
    Q_PROPERTY(QVariantList builtInSoundtracks READ builtInSoundtracks CONSTANT)
    Q_PROPERTY(QVariantList titlePresets READ titlePresets CONSTANT)
    Q_PROPERTY(QString auditioningSoundtrackId READ auditioningSoundtrackId NOTIFY auditionChanged)

  public:
    using VideoDurationProber = std::function<std::optional<double>(const QString &)>;
    using MediaProber = std::function<ProjectMediaExchange::ProbedLibraryMedia(const QString &)>;

    explicit EditorLibraryController(QObject *parent = nullptr);
    ~EditorLibraryController() override;

    void setProbers(VideoDurationProber videoProber, MediaProber mediaProber);
    void bind(EditorStore *store, EditorMediaSession *media, EditorPlaybackController *playback,
              EditorTimelineController *timeline, QString packagePath);
    void unbind();
    void refresh();

    bool panelVisible() const {
        return m_panelVisible;
    }
    void setPanelVisible(bool visible);
    bool isImporting() const {
        return m_importingActive || !m_importQueue.empty();
    }
    QVariantList recordingSources() const;
    QVariantList mediaFolders() const;
    QString activeFolderId() const {
        return m_activeFolderId;
    }
    void setActiveFolderId(const QString &folderId);
    QVariantList mediaAssets() const;
    QVariantList recentRecordings() const {
        return m_recentRecordings;
    }
    void setRecentRecordingsRoot(const QString &rootFolder);
    int recordingSourceCount() const;
    int mediaAssetCount() const;
    QString highlightedAssetId() const {
        return m_highlightedAssetId;
    }
    QString statusMessage() const {
        return m_statusMessage;
    }
    QVariantList builtInSoundtracks() const;
    QVariantList titlePresets() const;
    QString auditioningSoundtrackId() const {
        return m_auditioningSoundtrackId;
    }

    Q_INVOKABLE void togglePanel();
    Q_INVOKABLE void clearStatusMessage();
    Q_INVOKABLE void importRecordingProjectUrl(const QUrl &url);
    Q_INVOKABLE void importRecordingProject(const QString &projectPath);
    Q_INVOKABLE void importMediaFileUrl(const QUrl &url);
    Q_INVOKABLE void importMediaFile(const QString &filePath);
    Q_INVOKABLE void reconnectMediaAssetUrl(const QString &assetId, const QUrl &url);
    Q_INVOKABLE void reconnectMediaAsset(const QString &assetId, const QString &newFilePath);
    Q_INVOKABLE void insertRecordingToTimeline(const QString &sourceId);
    Q_INVOKABLE void insertRecordingToOverlayTrack(const QString &sourceId);
    Q_INVOKABLE void removeRecordingSource(const QString &sourceId);
    Q_INVOKABLE void addMediaAssetToTimeline(const QString &assetId,
                                             const QString &targetMode = QStringLiteral("overlay"));
    Q_INVOKABLE void removeMediaAsset(const QString &assetId);
    Q_INVOKABLE void auditionBuiltInSoundtrack(const QString &cueId);
    Q_INVOKABLE void stopSoundtrackAudition();
    Q_INVOKABLE QString addBuiltInSoundtrackToTimeline(const QString &cueId);
    Q_INVOKABLE QString createMediaFolder(const QString &name);
    Q_INVOKABLE bool renameMediaFolder(const QString &folderId, const QString &name);
    Q_INVOKABLE bool deleteMediaFolder(const QString &folderId);
    Q_INVOKABLE bool moveMediaAssetToFolder(const QString &assetId, const QString &folderId);
    Q_INVOKABLE void setAssetTrimRange(const QString &itemId, double inTime, double outTime);
    Q_INVOKABLE void clearAssetTrimRange(const QString &itemId);
    Q_INVOKABLE QVariantMap assetTrimRange(const QString &itemId) const;
    Q_INVOKABLE void refreshRecentRecordings();
    Q_INVOKABLE void importRecentRecording(const QString &projectPath);
    Q_INVOKABLE QString insertTitlePreset(const QString &presetId,
                                          const QString &text = QString());

  signals:
    void stateChanged();
    void libraryChanged();
    void recentRecordingsChanged();
    void auditionChanged();
    void errorOccurred(const QString &message);

  private:
    struct PendingImportTask {
        enum class Kind {
            recordingProject,
            mediaFile,
            reconnectAsset,
            builtInSoundtrack,
        };
        Kind kind = Kind::mediaFile;
        QString path;
        QString assetId;
        QString soundtrackId;
        QString soundtrackTitle;
        bool soundtrackIsMusic = false;
        QString preallocatedClipId;
    };

    void enqueueImportTask(PendingImportTask task);
    void startNextImport();
    double primarySourceDuration() const;
    std::pair<double, double> resolvedTrimRange(const QString &itemId, double totalDuration) const;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_media;
    QPointer<EditorPlaybackController> m_playback;
    QPointer<EditorTimelineController> m_timeline;
    QString m_packagePath;
    QString m_recentRecordingsRoot;
    QString m_activeFolderId;
    QVariantList m_recentRecordings;
    QMap<QString, QPair<double, double>> m_trimRanges;
    QString m_highlightedAssetId;
    QString m_statusMessage;
    bool m_panelVisible = false;
    bool m_importingActive = false;
    quint64 m_opGeneration = 0;
    std::deque<PendingImportTask> m_importQueue;
    QString m_auditioningSoundtrackId;
    VideoDurationProber m_videoProber;
    MediaProber m_mediaProber;
};

} // namespace dogsc
