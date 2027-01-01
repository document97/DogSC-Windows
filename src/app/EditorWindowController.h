// Hosts the editor window's session, workspace, media preparation, playback
// controller, shared preview surface glue and toolbar/stage actions.
// Ports DogSCApp/RecordingProjectEditor.swift, EditorView.swift,
// EditorViewCropAndPreset.swift and CanvasPreview's evaluation pipeline.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "AppDialog.h"
#include "EditorAiAssistantController.h"
#include "EditorCanvasInteractionController.h"
#include "EditorExportController.h"
#include "EditorInspectorController.h"
#include "EditorLibraryController.h"
#include "EditorPresentation.h"
#include "EditorTimelineController.h"
#include "FirstUseTourController.h"
#include "editor/AppPreferences.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/PreviewPlaybackEvaluation.h"
#include "editor/ProjectEditorController.h"
#include "preview/PreviewSurfaceItem.h"
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>
namespace dogsc {

class EditorWindowController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY sessionChanged)
    Q_PROPERTY(bool opening READ isOpening NOTIFY sessionChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY sessionChanged)
    Q_PROPERTY(QString transitionTitle READ transitionTitle NOTIFY sessionChanged)
    Q_PROPERTY(QString projectTitle READ projectTitle NOTIFY projectChanged)
    Q_PROPERTY(QString packagePath READ packagePath NOTIFY sessionChanged)
    Q_PROPERTY(bool hasSourceMedia READ hasSourceMedia NOTIFY sessionChanged)
    Q_PROPERTY(bool hasCameraMedia READ hasCameraMedia NOTIFY sessionChanged)
    Q_PROPERTY(bool isMediaExchangeRunning READ isMediaExchangeRunning NOTIFY mediaExchangeChanged)
    Q_PROPERTY(bool canExportSourceMedia READ canExportSourceMedia NOTIFY mediaExchangeChanged)
    Q_PROPERTY(bool canReplaceCamera READ canReplaceCamera NOTIFY mediaExchangeChanged)
    Q_PROPERTY(QString persistenceState READ persistenceState NOTIFY persistenceChanged)
    Q_PROPERTY(QString persistenceTitle READ persistenceTitle NOTIFY persistenceChanged)
    Q_PROPERTY(QString persistenceAccessibility READ persistenceAccessibility NOTIFY persistenceChanged)
    Q_PROPERTY(QString persistenceIdentifier READ persistenceIdentifier NOTIFY persistenceChanged)
    Q_PROPERTY(QString persistenceFailureMessage READ persistenceFailureMessage NOTIFY persistenceChanged)

    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QString undoActionName READ undoActionName NOTIFY historyChanged)
    Q_PROPERTY(QString redoActionName READ redoActionName NOTIFY historyChanged)
    Q_PROPERTY(int undoToastId READ undoToastId NOTIFY undoToastChanged)
    Q_PROPERTY(bool undoToastIsRedo READ undoToastIsRedo NOTIFY undoToastChanged)
    Q_PROPERTY(QString undoToastActionName READ undoToastActionName NOTIFY undoToastChanged)

    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY noticeChanged)
    Q_PROPERTY(quint64 errorRevision READ errorRevision NOTIFY noticeChanged)
    Q_PROPERTY(QString noticeTitle READ noticeTitle NOTIFY noticeChanged)
    Q_PROPERTY(QString noticeDetail READ noticeDetail NOTIFY noticeChanged)
    Q_PROPERTY(double noticeLifetime READ noticeLifetime NOTIFY noticeChanged)

    Q_PROPERTY(QString selectedInspector READ selectedInspector NOTIFY selectionChanged)
    Q_PROPERTY(bool cameraAvailable READ cameraAvailable NOTIFY mediaChanged)
    Q_PROPERTY(bool audioAvailable READ audioAvailable NOTIFY mediaChanged)
    Q_PROPERTY(bool cursorAvailable READ cursorAvailable NOTIFY sessionChanged)
    Q_PROPERTY(QVariantList inspectorTabs READ inspectorTabs NOTIFY inspectorTabsChanged)

    Q_PROPERTY(bool isCropping READ isCropping NOTIFY projectChanged)
    Q_PROPERTY(QVariantMap cropDraft READ cropDraftMap NOTIFY projectChanged)
    Q_PROPERTY(QString canvasAspectRatio READ canvasAspectRatioId NOTIFY projectChanged)
    Q_PROPERTY(QString canvasAspectRatioLabel READ canvasAspectRatioLabel NOTIFY projectChanged)
    Q_PROPERTY(bool canvasAspectIsPortrait READ canvasAspectIsPortrait NOTIFY projectChanged)
    Q_PROPERTY(double canvasCustomWidth READ canvasCustomWidth NOTIFY projectChanged)
    Q_PROPERTY(double canvasCustomHeight READ canvasCustomHeight NOTIFY projectChanged)
    Q_PROPERTY(double sourceAspectRatio READ sourceAspectRatio NOTIFY mediaChanged)
    Q_PROPERTY(double stageAspectRatio READ stageAspectRatio NOTIFY projectChanged)
    Q_PROPERTY(QSizeF sourcePixelSize READ sourcePixelSize NOTIFY mediaChanged)

    Q_PROPERTY(QString previewResolutionMode READ previewResolutionMode NOTIFY preferencesChanged)
    Q_PROPERTY(QString previewFullLabel READ previewFullLabel CONSTANT)
    Q_PROPERTY(QString previewFullDetail READ previewFullDetail CONSTANT)
    Q_PROPERTY(QString previewLowLabel READ previewLowLabel CONSTANT)
    Q_PROPERTY(QString previewLowDetail READ previewLowDetail CONSTANT)

    Q_PROPERTY(bool isPlaying READ isPlaying NOTIFY playbackChanged)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY playbackChanged)
    Q_PROPERTY(double monitorPlaybackRate READ monitorPlaybackRate WRITE setMonitorPlaybackRate NOTIFY playbackChanged)
    Q_PROPERTY(bool loopPlaybackEnabled READ loopPlaybackEnabled WRITE setLoopPlaybackEnabled NOTIFY playbackChanged)
    Q_PROPERTY(bool seekAutoPlayEnabled READ seekAutoPlayEnabled WRITE setSeekAutoPlayEnabled NOTIFY playbackChanged)
    Q_PROPERTY(double outputTime READ outputTime NOTIFY timeChanged)
    Q_PROPERTY(double outputDuration READ outputDuration NOTIFY mediaChanged)
    Q_PROPERTY(QString currentTimeText READ currentTimeText NOTIFY timeChanged)
    Q_PROPERTY(QString durationText READ durationText NOTIFY mediaChanged)

    Q_PROPERTY(bool previewStatusVisible READ previewStatusVisible NOTIFY mediaChanged)
    Q_PROPERTY(QString previewStatusTitle READ previewStatusTitle NOTIFY mediaChanged)
    Q_PROPERTY(QString previewStatusDetail READ previewStatusDetail NOTIFY mediaChanged)
    Q_PROPERTY(bool previewStatusShowsProgress READ previewStatusShowsProgress NOTIFY mediaChanged)
    Q_PROPERTY(bool previewStatusBlocking READ previewStatusBlocking NOTIFY mediaChanged)

    Q_PROPERTY(bool sleepCovered READ sleepCovered NOTIFY sleepChanged)
    Q_PROPERTY(int restingCoverRevision READ restingCoverRevision NOTIFY restingCoverChanged)
    Q_PROPERTY(bool hasRestingCover READ hasRestingCover NOTIFY restingCoverChanged)
    Q_PROPERTY(bool isEditorActive READ isEditorActive NOTIFY activityChanged)
    Q_PROPERTY(QObject *timeline READ timelineObject CONSTANT)
    Q_PROPERTY(QObject *inspector READ inspectorObject CONSTANT)
    Q_PROPERTY(QObject *exporter READ exportObject CONSTANT)
    Q_PROPERTY(QObject *library READ libraryObject CONSTANT)
    Q_PROPERTY(QObject *aiAssistant READ aiAssistantObject CONSTANT)
    Q_PROPERTY(QObject *canvasOverlay READ canvasOverlayObject CONSTANT)
    Q_PROPERTY(QObject *tour READ tourObject CONSTANT)
    Q_PROPERTY(QVariantList recentProjects READ recentProjects NOTIFY recentProjectsChanged)

  public:
    struct Dependencies {
        ProjectEditorController::Loader loader = ProjectOpenSnapshot::load;
        EditorMediaSession::Preparation prepareMedia;
        EditorThumbnailDecoderFactory thumbnailFactory;
        EditorPlaybackController::TransportFactory transportFactory;
        EditorPlaybackController::PausedFrameDecoder pausedFrameDecoder;
        std::shared_ptr<ProjectSessionPersisting> persistenceBackend;
        std::chrono::milliseconds autosaveDelay{350};
        std::function<void(const QString &)> revealPath;
        std::function<bool(const QString &)> trashPath;
        std::function<std::optional<double>(const QString &)> probeCameraReplacement;
        bool suspendsWhenInactive = true;
    };

    EditorWindowController(AppPreferences *preferences, QString workingFolder,
                           Dependencies dependencies = {}, QObject *parent = nullptr);
    ~EditorWindowController() override;

    void setDialogPresenter(AppDialogPresenter *dialogs) {
        m_dialogs = dialogs;
    }

    bool isOpen() const;
    bool isOpening() const;
    QString phase() const;
    QString transitionTitle() const;
    QString projectTitle() const;
    QString packagePath() const;
    bool hasSourceMedia() const;
    bool hasCameraMedia() const;
    bool isMediaExchangeRunning() const {
        return m_isMediaExchangeRunning;
    }
    bool canExportSourceMedia() const;
    bool canReplaceCamera() const;
    QString persistenceState() const;
    QString persistenceTitle() const;
    QString persistenceAccessibility() const;
    QString persistenceIdentifier() const;
    QString persistenceFailureMessage() const;

    bool canUndo() const;
    bool canRedo() const;
    QString undoActionName() const;
    QString redoActionName() const;
    int undoToastId() const {
        return m_undoToastId;
    }
    bool undoToastIsRedo() const {
        return m_undoToastIsRedo;
    }
    QString undoToastActionName() const {
        return m_undoToastActionName;
    }

    QString errorMessage() const {
        return m_errorMessage;
    }
    quint64 errorRevision() const {
        return m_errorRevision;
    }
    QString noticeTitle() const;
    QString noticeDetail() const;
    double noticeLifetime() const;

    QString selectedInspector() const;
    bool cameraAvailable() const;
    bool audioAvailable() const;
    bool cursorAvailable() const;
    QVariantList inspectorTabs() const;

    bool isCropping() const;
    EditorCropPresentation cropPresentation() const;
    QVariantMap cropDraftMap() const;
    QString canvasAspectRatioId() const;
    QString canvasAspectRatioLabel() const;
    bool canvasAspectIsPortrait() const;
    double canvasCustomWidth() const;
    double canvasCustomHeight() const;
    double sourceAspectRatio() const;
    double stageAspectRatio() const;
    QSizeF sourcePixelSize() const;

    QString previewResolutionMode() const;
    QString previewFullLabel() const;
    QString previewFullDetail() const;
    QString previewLowLabel() const;
    QString previewLowDetail() const;

    bool isPlaying() const;
    bool canPlay() const;
    double monitorPlaybackRate() const;
    bool loopPlaybackEnabled() const;
    bool seekAutoPlayEnabled() const;
    Q_INVOKABLE void setMonitorPlaybackRate(double rate);
    Q_INVOKABLE void cycleMonitorPlaybackRate();
    Q_INVOKABLE void setLoopPlaybackEnabled(bool enabled);
    Q_INVOKABLE void toggleLoopPlayback();
    Q_INVOKABLE void setSeekAutoPlayEnabled(bool enabled);
    Q_INVOKABLE void toggleSeekAutoPlay();
    double outputTime() const;
    double outputDuration() const;
    QString currentTimeText() const;
    QString durationText() const;

    bool previewStatusVisible() const;
    QString previewStatusTitle() const;
    QString previewStatusDetail() const;
    bool previewStatusShowsProgress() const;
    bool previewStatusBlocking() const;

    bool sleepCovered() const {
        return m_sleepCovered;
    }
    int restingCoverRevision() const {
        return m_restingCoverRevision;
    }
    bool hasRestingCover() const {
        return !m_frostedRestingImage.isNull();
    }
    QImage frostedRestingImage() const {
        return m_frostedRestingImage;
    }
    bool isEditorActive() const {
        return m_isEditorActive;
    }

    // Direct access for tests and future U3-B/U3-C/U3-D sub-controllers.
    EditorStore *editorStore() const;
    EditorMediaSession *mediaSession() const {
        return m_mediaSession.get();
    }
    EditorPlaybackController *playbackController() const {
        return m_playbackController.get();
    }
    ProjectEditorController *projectController() const {
        return m_controller.get();
    }
    ProjectWorkspace *workspace() const {
        return m_workspace.get();
    }
    EditorTimelineController *timeline() const {
        return m_timeline.get();
    }
    QObject *timelineObject() const {
        return m_timeline.get();
    }
    EditorInspectorController *inspector() const {
        return m_inspector.get();
    }
    QObject *inspectorObject() const {
        return m_inspector.get();
    }
    EditorExportController *exporter() const {
        return m_exporter.get();
    }
    QObject *exportObject() const {
        return m_exporter.get();
    }
    EditorLibraryController *library() const {
        return m_library.get();
    }
    QObject *libraryObject() const {
        return m_library.get();
    }
    AppPreferences *preferences() const {
        return m_preferences;
    }
    EditorAiAssistantController *aiAssistant() const {
        return m_aiAssistant.get();
    }
    QObject *aiAssistantObject() const {
        return m_aiAssistant.get();
    }
    EditorCanvasInteractionController *canvasOverlay() const {
        return m_canvasOverlay.get();
    }
    QObject *canvasOverlayObject() const {
        return m_canvasOverlay.get();
    }
    FirstUseTourController *tour() const {
        return m_tour.get();
    }
    QObject *tourObject() const {
        return m_tour.get();
    }
    QString importBackgroundAssetFile(const QString &filePath);

    // Lifecycle barriers matching RecordingProjectEditor.swift.
    void closeForReplacement(std::function<void(bool)> completion);
    void flushForTermination(std::function<void(bool)> completion);
    void shutdown();

    // QML-facing commands.
    Q_INVOKABLE void openProject(const QString &path);
    Q_INVOKABLE void openProjectUrl(const QUrl &url);
    Q_INVOKABLE void presentEditor();
    Q_INVOKABLE void importVideoFile(const QString &filePath);
    Q_INVOKABLE void importVideoUrl(const QUrl &url);
    Q_INVOKABLE void handleDroppedUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void refreshRecentProjects();
    QVariantList recentProjects() const {
        return m_recentProjects;
    }
    Q_INVOKABLE void requestClose();
    Q_INVOKABLE void saveNow();
    Q_INVOKABLE void revealProject();
    Q_INVOKABLE QString resolvedProjectsFolderPath() const;
    Q_INVOKABLE QString resolvedExportFolderPath() const;
    Q_INVOKABLE void openProjectsFolder();
    Q_INVOKABLE void openExportFolder();
    Q_INVOKABLE void deleteProject();
    Q_INVOKABLE void renameProject(const QString &newTitle);
    Q_INVOKABLE void exportSourceMediaToDirectory(const QString &parentFolder);
    Q_INVOKABLE void exportSourceMediaToUrl(const QUrl &url);
    Q_INVOKABLE void replaceCameraFromFile(const QString &filePath);
    Q_INVOKABLE void replaceCameraFromUrl(const QUrl &url);

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void reportError(const QString &message);
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void reportPersistenceFailure();

    Q_INVOKABLE void selectInspector(const QString &tabId);
    Q_INVOKABLE void selectCanvas();
    Q_INVOKABLE void clearSelection();

    Q_INVOKABLE void setAspectRatioPreset(const QString &presetId);
    Q_INVOKABLE void setAspectOrientation(bool portrait);
    Q_INVOKABLE bool setCustomAspectRatio(double width, double height);
    Q_INVOKABLE bool isValidCustomAspectRatio(double width, double height) const;

    Q_INVOKABLE void beginCrop();
    Q_INVOKABLE void beginCropDrag();
    Q_INVOKABLE void updateCropMove(double dx, double dy);
    Q_INVOKABLE void updateCropResize(const QString &handle, double dx, double dy);
    Q_INVOKABLE void endCropDrag();
    Q_INVOKABLE void resetCrop();
    Q_INVOKABLE void discardCrop();
    Q_INVOKABLE void confirmCrop();

    Q_INVOKABLE void setPreviewResolutionMode(const QString &mode);
    Q_INVOKABLE void toggleAppearance(bool currentlyDark);

    Q_INVOKABLE void togglePlayback();
    Q_INVOKABLE void togglePlaybackFromSpace();
    Q_INVOKABLE void stepFrames(int frames);
    Q_INVOKABLE void seekTo(double seconds);
    Q_INVOKABLE void beginScrubbing();
    Q_INVOKABLE void updateScrubbing(double seconds);
    Q_INVOKABLE void endScrubbing();
    Q_INVOKABLE void updateHoverPreview(double seconds);
    Q_INVOKABLE void endHoverPreview();

    Q_INVOKABLE void addMosaicAtPlayhead();
    Q_INVOKABLE void addStickerFromUrl(const QUrl &url);
    Q_INVOKABLE void addStickerFromFile(const QString &filePath);
    Q_INVOKABLE bool canPasteOverlayImage() const;
    Q_INVOKABLE void pasteOverlayImage();

    Q_INVOKABLE void requestExport();
    Q_INVOKABLE void requestShortcutCheatsheet();
    Q_INVOKABLE void toggleRecorderBar();
    Q_INVOKABLE void openShortcutsSettings();

    Q_INVOKABLE void attachPreviewSurface(QObject *surfaceItem);
    Q_INVOKABLE void updatePreviewViewport(double width, double height, double displayScale);
    Q_INVOKABLE void setWindowActive(bool active);
    Q_INVOKABLE void resignWindowKey();
    Q_INVOKABLE void finishSleepCoverTransition(bool covered);

    Q_INVOKABLE QVariantMap computeLayout(double windowWidth, double windowHeight,
                                          double screenWidth, double screenHeight,
                                          double preferredTimelineHeight) const;
    Q_INVOKABLE QVariantMap fittedCropSourceRect(double canvasWidth, double canvasHeight) const;

  signals:
    void sessionChanged();
    void projectChanged();
    void persistenceChanged();
    void historyChanged();
    void undoToastChanged();
    void noticeChanged();
    void selectionChanged();
    void mediaChanged();
    void mediaExchangeChanged();
    void sourceMediaExported(const QString &folderPath);
    void cameraReplaced(const QString &cameraPath);
    void inspectorTabsChanged();
    void preferencesChanged();
    void playbackChanged();
    void timeChanged();
    void sleepChanged();
    void restingCoverChanged();
    void activityChanged();
    void presentWindowRequested();
    void closeWindowRequested();
    void exportSheetRequested();
    void shortcutCheatsheetRequested();
    void toggleRecorderBarRequested();
    void openShortcutsSettingsRequested();
    void recentProjectsChanged();

  private:
    const RecorderProject *currentProject() const;
    const RecorderProject *currentPreviewProject() const;
    EditorMediaRequest buildMediaRequest(const EditorSessionContext &,
                                         const RecorderProject &) const;
    EditorCameraTimingRequest buildCameraTimingRequest(const EditorSessionContext &,
                                                       const RecorderProject &) const;
    RecorderProject overlayAuthoringProject(const RecorderProject &project, double playbackTime,
                                            const StickerTransitionTrack &stickerTrack) const;
    RecorderProject cropSourceProject(const RecorderProject &project) const;
    void onContextChanged();
    void attachStore(EditorStore *);
    void syncMediaPreparation();
    void syncPlaybackInstallation();
    void syncAudioToPlayback();
    void prewarmPointerTrack();
    void syncPreviewSurface();
    void syncWallpaperAndStickers();
    void updateFrostedRestingCover();
    void presentUndoToast(bool redo, const QString &actionName);
    void resolveExternalAction();
    double overlayInsertionTime() const;
    void commitSticker(const QString &relativePath);

    QPointer<AppPreferences> m_preferences;
    QPointer<AppDialogPresenter> m_dialogs;
    QString m_workingFolder;
    Dependencies m_deps;
    std::unique_ptr<ProjectWorkspace> m_workspace;
    std::unique_ptr<ProjectEditorController> m_controller;
    std::shared_ptr<const EditorSessionContext> m_context;
    std::unique_ptr<EditorMediaSession> m_mediaSession;
    std::unique_ptr<EditorPlaybackController> m_playbackController;
    QPointer<PreviewSurfaceItem> m_previewSurface;

    std::optional<EditorInspectorTab> m_explicitInspectorTab;
    std::optional<NormalizedCrop> m_cropDragOrigin;
    bool m_isCrossingSaveBarrier = false;
    bool m_isMediaExchangeRunning = false;
    bool m_isDeletingProject = false;
    bool m_isEditorActive = true;
    bool m_sleepCovered = false;

    QString m_errorMessage;
    quint64 m_errorRevision = 0;

    int m_undoToastId = 0;
    bool m_undoToastIsRedo = false;
    QString m_undoToastActionName;
    QTimer m_undoToastTimer;

    QSizeF m_canvasPointSize{640.0, 360.0};
    double m_displayScale = 1.0;

    std::unique_ptr<EditorCanvasPlaybackTrackCache> m_trackCache;
    EditorCanvasPlaybackPlanCache m_planCache;
    EditorCanvasEffectPrewarmPlanCache m_effectPrewarmCache;
    EditorCanvasCropSourceFrameCache m_cropSourceFrameCache;
    std::shared_ptr<CanvasPlaybackEvaluationContext> m_latestEvaluation;
    std::optional<EditorCanvasPlaybackPlanCache::Handle> m_latestPlanCacheHandle;
    std::optional<SharedPreviewPlaybackFrame> m_latestCropFrame;
    quint64 m_evalProjectRevision = 1;

    std::optional<BackgroundSource> m_loadedWallpaperSource;
    QImage m_resolvedWallpaperImage;
    QString m_resolvedWallpaperVideoPath;
    quint64 m_wallpaperLoadGen = 0;
    QHash<QString, QImage> m_resolvedStickerImages;
    quint64 m_stickerLoadGen = 0;

    qint64 m_frostedSourceKey = 0;
    QImage m_frostedRestingImage;
    int m_restingCoverRevision = 0;

    QString m_cachedCurrentTimeText = QStringLiteral("00:00.00");
    int m_lastDisplayedCentiseconds = -1;
    std::unique_ptr<EditorTimelineController> m_timeline;
    std::unique_ptr<EditorInspectorController> m_inspector;
    std::unique_ptr<EditorExportController> m_exporter;
    std::unique_ptr<EditorLibraryController> m_library;
    std::unique_ptr<EditorAiAssistantController> m_aiAssistant;
    std::unique_ptr<EditorCanvasInteractionController> m_canvasOverlay;
    std::unique_ptr<FirstUseTourController> m_tour;
    QVariantList m_recentProjects;
};

} // namespace dogsc
