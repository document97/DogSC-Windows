// Ports DogSCApp/EditorExportViews.swift (EditorExportEstimate + ExportSheet
// state machine) wired to VideoExporter and EditorExportRequestBuilder.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/AppPreferences.h"
#include "editor/EditorExport.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorStore.h"
#include "export/VideoExporter.h"
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace dogsc {

class EditorWindowController;

struct EditorExportEstimate {
    double outputDuration = 0.0;
    qint64 byteCount = 0;

    static std::optional<EditorExportEstimate>
    make(const ProjectTimelineMediaPlan &mediaPlan, QSizeF sourceDisplaySize,
         const RecorderProject &project, ExportOutputKind outputKind, bool includesAudio,
         std::optional<MediaTimeRange> outputRange = std::nullopt,
         ExportVideoCodec defaultCodec = ExportVideoCodec::h264,
         ExportQuality defaultQuality = ExportQuality::high);
};

class EditorExportController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool open READ isOpen NOTIFY stateChanged)
    Q_PROPERTY(bool isRangeScope READ isRangeScope NOTIFY stateChanged)
    Q_PROPERTY(int selectedSegmentCount READ selectedSegmentCount NOTIFY stateChanged)
    Q_PROPERTY(QString rangeSummaryText READ rangeSummaryText NOTIFY stateChanged)

    Q_PROPERTY(QString outputKind READ outputKind NOTIFY stateChanged)
    Q_PROPERTY(QString fileExtension READ fileExtension NOTIFY stateChanged)
    Q_PROPERTY(QString outputBaseName READ outputBaseName NOTIFY stateChanged)
    Q_PROPERTY(QString outputDirectory READ outputDirectory NOTIFY stateChanged)
    Q_PROPERTY(QString outputPath READ outputPath NOTIFY stateChanged)
    Q_PROPERTY(QString outputNameError READ outputNameError NOTIFY stateChanged)

    Q_PROPERTY(QString resolution READ resolution NOTIFY stateChanged)
    Q_PROPERTY(int frameRate READ frameRate NOTIFY stateChanged)
    Q_PROPERTY(QString videoCodec READ videoCodec NOTIFY stateChanged)
    Q_PROPERTY(QString videoCodecLabel READ videoCodecLabel NOTIFY stateChanged)
    Q_PROPERTY(QString quality READ quality NOTIFY stateChanged)
    Q_PROPERTY(QString qualityLabel READ qualityLabel NOTIFY stateChanged)
    Q_PROPERTY(QString qualityDetail READ qualityDetail NOTIFY stateChanged)
    Q_PROPERTY(bool matchesDefaultExportSpec READ matchesDefaultExportSpec NOTIFY stateChanged)

    Q_PROPERTY(QString dimensionsText READ dimensionsText NOTIFY stateChanged)
    Q_PROPERTY(QString durationText READ durationText NOTIFY stateChanged)
    Q_PROPERTY(QString estimatedSizeText READ estimatedSizeText NOTIFY stateChanged)
    Q_PROPERTY(QString summaryText READ summaryText NOTIFY stateChanged)

    Q_PROPERTY(bool preparedMixHasAudio READ preparedMixHasAudio NOTIFY stateChanged)
    Q_PROPERTY(bool mediaReady READ mediaReady NOTIFY stateChanged)
    Q_PROPERTY(QString mediaErrorMessage READ mediaErrorMessage NOTIFY stateChanged)

    Q_PROPERTY(bool canStartExport READ canStartExport NOTIFY stateChanged)
    Q_PROPERTY(bool canDirectCopyRaw READ canDirectCopyRaw NOTIFY stateChanged)
    Q_PROPERTY(QString disabledExportReason READ disabledExportReason NOTIFY stateChanged)
    Q_PROPERTY(QString exportActionTitle READ exportActionTitle NOTIFY stateChanged)

    Q_PROPERTY(bool isExporting READ isExporting NOTIFY stateChanged)
    Q_PROPERTY(double exportProgress READ exportProgress NOTIFY stateChanged)
    Q_PROPERTY(QString statusTitle READ statusTitle NOTIFY stateChanged)
    Q_PROPERTY(QString elapsedLabel READ elapsedLabel NOTIFY stateChanged)
    Q_PROPERTY(QString remainingLabel READ remainingLabel NOTIFY stateChanged)
    Q_PROPERTY(QString cacheReuseText READ cacheReuseText NOTIFY stateChanged)
    Q_PROPERTY(QString completedExportPath READ completedExportPath NOTIFY stateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)

  public:
    explicit EditorExportController(EditorWindowController *owner, AppPreferences *preferences,
                                    std::function<void(const QString &)> revealPath = {},
                                    QObject *parent = nullptr);
    ~EditorExportController() override;

    void bind(EditorStore *store, EditorMediaSession *media, QString packagePath);
    void unbind();

    bool isOpen() const {
        return m_open;
    }
    bool isRangeScope() const {
        return m_scope.outputRange().has_value();
    }
    int selectedSegmentCount() const {
        return m_scope.selectedSegmentCount;
    }
    QString rangeSummaryText() const;

    QString outputKind() const;
    QString fileExtension() const;
    QString outputBaseName() const;
    QString outputDirectory() const;
    QString outputPath() const {
        return m_selectedOutputPath;
    }
    QString outputNameError() const {
        return m_outputNameError;
    }

    QString resolution() const;
    int frameRate() const;
    QString videoCodec() const;
    QString videoCodecLabel() const;
    QString quality() const;
    QString qualityLabel() const;
    QString qualityDetail() const;
    bool matchesDefaultExportSpec() const;

    QString dimensionsText() const;
    QString durationText() const;
    QString estimatedSizeText() const;
    QString summaryText() const;

    bool preparedMixHasAudio() const;
    bool mediaReady() const;
    QString mediaErrorMessage() const;

    bool canStartExport() const;
    bool canDirectCopyRaw() const;
    QString disabledExportReason() const;
    QString exportActionTitle() const;

    bool isExporting() const;
    double exportProgress() const;
    QString statusTitle() const;
    QString elapsedLabel() const;
    QString remainingLabel() const;
    QString cacheReuseText() const;
    QString completedExportPath() const;
    QString errorMessage() const;

    VideoExporter *videoExporter() const {
        return m_exporter.get();
    }

    // Pure helpers (tested directly).
    static QString normalizedOutputFileName(const QString &text);
    static QString validateOutputFileName(const QString &text);
    static QString formatByteCount(qint64 bytes);
    static QString formatExportTimecode(double seconds);

    // QML commands.
    Q_INVOKABLE void openFullExport();
    Q_INVOKABLE void openRangeExport();
    Q_INVOKABLE void closeSheet();

    Q_INVOKABLE void setOutputKind(const QString &kind);
    Q_INVOKABLE void setResolution(const QString &resolutionId);
    Q_INVOKABLE void setFrameRate(int fps);
    Q_INVOKABLE void setVideoCodec(const QString &codecId);
    Q_INVOKABLE void setQuality(const QString &qualityId);
    Q_INVOKABLE void saveCurrentAsDefaultExportSpec();
    Q_INVOKABLE bool setOutputBaseName(const QString &name);
    Q_INVOKABLE void setOutputDirectoryUrl(const QUrl &url);
    Q_INVOKABLE void setOutputDirectory(const QString &folderPath);

    Q_INVOKABLE void startExport();
    Q_INVOKABLE void startDirectCopyRaw();
    Q_INVOKABLE void cancelExport();
    Q_INVOKABLE void revealExportedFile();
    Q_INVOKABLE void openExportFolder();

  signals:
    void stateChanged();

  private:
    QString projectDisplayName() const;
    QString suggestedProjectName() const;
    ExportVideoCodec defaultVideoCodec() const;
    ExportQuality defaultQuality() const;
    ExportVideoCodec resolvedVideoCodec() const;
    ExportQuality resolvedQuality() const;
    void refreshSuggestedOutputPath();
    void resetCompletionIfNeeded();
    std::optional<QString> resolveWallpaperPath(const BackgroundSource &) const;
    QHash<QString, QString> resolveStickerPaths(const RecorderProject &) const;

    QPointer<EditorWindowController> m_owner;
    QPointer<AppPreferences> m_preferences;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_media;
    QString m_packagePath;
    std::function<void(const QString &)> m_revealPath;
    std::unique_ptr<VideoExporter> m_exporter;

    bool m_open = false;
    EditorExportScope m_scope = EditorExportScope::fullProject();
    ExportOutputKind m_outputKind = ExportOutputKind::video;
    QString m_selectedOutputPath;
    std::optional<QString> m_customBaseName;
    std::optional<QString> m_outputDirectory;
    QString m_outputNameError;
    QString m_requestErrorMessage;
    QString m_activeExportFingerprint;
    QString m_cachedCompletedPath;
    bool m_isCacheCopying = false;
    quint64 m_cacheOpGeneration = 0;
    std::shared_ptr<std::atomic<bool>> m_cacheCopyCancelled;
};

} // namespace dogsc
