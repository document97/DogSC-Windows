#pragma once
#include "AppDialog.h"
#include "editor/AppPreferences.h"
#include "CameraPreviewController.h"
#include "CaptureDeviceLifecycle.h"
#include "CaptureSetupController.h"
#include "CaptureWindowSelector.h"
#include "RecordingMarkerHotKey.h"
#include "platform/windows/RecordingSessionController.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QScreen>
#include <QThreadPool>
#include <QVariantList>
#include <condition_variable>
#include <memory>
#include <mutex>
namespace dogsc {

// The selector side of CaptureSetupController exposed to QML. The pickers
// (display highlight, window hover, area drag) report back here with the
// token of the session they serve.
class RecorderSelectorBridge : public QObject, public CaptureSetupSelectorPresenting {
    Q_OBJECT
    Q_PROPERTY(QString source READ source NOTIFY changed)
    Q_PROPERTY(QVariantList displays READ displays NOTIFY changed)
    Q_PROPERTY(QVariantList windows READ windows NOTIFY changed)
    Q_PROPERTY(QVariant areaDisplayId READ areaDisplayId NOTIFY changed)
    Q_PROPERTY(QVariant selectedDisplayId READ selectedDisplayId NOTIFY changed)
    Q_PROPERTY(QVariantMap recordingOverlay READ recordingOverlay NOTIFY changed)
    Q_PROPERTY(CaptureWindowSelector *windowSelector READ windowSelector CONSTANT)
  public:
    explicit RecorderSelectorBridge(QObject *parent = nullptr);
    CaptureWindowSelector *windowSelector() {
        return &m_windowSelector;
    }
    QString source() const {
        return m_source;
    }
    QVariantList displays() const {
        return m_displayList;
    }
    QVariantList windows() const;
    QVariant areaDisplayId() const {
        return m_areaDisplayId ? QVariant(*m_areaDisplayId) : QVariant();
    }
    QVariant selectedDisplayId() const {
        return m_selectedDisplayId ? QVariant(*m_selectedDisplayId) : QVariant();
    }
    QVariantMap recordingOverlay() const {
        return m_recordingOverlay;
    }
    void setWindows(const QVector<CaptureWindowInfo> &windows) {
        m_windows = windows;
        emit changed();
    }

    Q_INVOKABLE void chooseDisplay(quint32 id);
    Q_INVOKABLE void startDisplay(quint32 id);
    Q_INVOKABLE void startSelectedDisplay();
    // Screens came or went: a removed chosen display cancels the picker
    // rather than silently becoming another one.
    void refreshDisplays();
    std::function<QVector<CaptureDisplayInfo>()> displaysProvider = CaptureCatalog::displays;
    Q_INVOKABLE void chooseWindow(quint32 id);
    Q_INVOKABLE void startWindow(quint32 id);
    Q_INVOKABLE void unlockWindow();
    Q_INVOKABLE void areaChanged(double x, double y, double width, double height);
    Q_INVOKABLE void finishArea(quint32 displayId, double x, double y, double width,
                                double height);
    Q_INVOKABLE void cancel();
    // The QScreen showing a display, to place an overlay on it.
    Q_INVOKABLE QScreen *screenFor(quint32 displayId) const;
    Q_INVOKABLE QString screenNameFor(quint32 displayId) const;

    void startDisplay(const QVector<CaptureDisplayInfo> &, quint64 token) override;
    void startWindow(quint64 token) override;
    void startArea(std::optional<quint32> displayId, quint64 token, AreaCompletion) override;
    void stopAll(bool preservingRetiringSelections) override;
    void beginRecordingPresentation(const CaptureConfiguration &) override;
  signals:
    void changed();

  private:
    void open(const QString &source, quint64 token);
    void setDisplays(const QVector<CaptureDisplayInfo> &);
    std::optional<CaptureDisplayInfo> display(quint32 id) const;
    QString m_source;
    std::optional<quint64> m_token;
    QVector<CaptureDisplayInfo> m_displays;
    QVector<CaptureWindowInfo> m_windows;
    QVariantList m_displayList;
    std::optional<quint32> m_selectedDisplayId;
    std::optional<quint32> m_areaDisplayId;
    AreaCompletion m_areaCompletion;
    QVariantMap m_recordingOverlay;
    CaptureWindowSelector m_windowSelector;
};

// What the completion card shows of a finished take.
struct CompletionPreview {
    QImage image;
    std::optional<double> duration;
    std::optional<QSize> size;
    // "02:05 · 1920 × 1080", or "屏幕录制" when nothing is known.
    QString metadata() const;
};

// AppModel's recording side: the setup island's state, live inputs, the
// recording lifecycle and the completed take. Recording calls block, so they
// run one at a time on a private single-thread pool.
class RecorderModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString phase READ phase NOTIFY changed)
    Q_PROPERTY(QString transitionTitle READ transitionTitle NOTIFY changed)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(QString selectedSource READ selectedSource NOTIFY changed)
    Q_PROPERTY(QString confirmedSource READ confirmedSource NOTIFY changed)
    Q_PROPERTY(QString startAvailability READ startAvailabilityName NOTIFY changed)
    Q_PROPERTY(bool canStartRecording READ canStartRecording NOTIFY changed)
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList microphones READ microphones NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList cameraResolutions READ cameraResolutions NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList audioApps READ audioApps NOTIFY devicesChanged)
    Q_PROPERTY(QVariantMap configuration READ configurationMap NOTIFY changed)
    Q_PROPERTY(QString cameraFormatLabel READ cameraFormatLabel NOTIFY changed)
    Q_PROPERTY(bool cameraMirrored READ cameraMirrored WRITE setCameraMirrored NOTIFY changed)
    Q_PROPERTY(bool cameraStudioOpen READ cameraStudioOpen NOTIFY changed)
    Q_PROPERTY(bool beautyEnabled READ beautyEnabled WRITE setBeautyEnabled NOTIFY changed)
    Q_PROPERTY(double beautySmoothing READ beautySmoothing WRITE setBeautySmoothing NOTIFY changed)
    Q_PROPERTY(double beautyWhitening READ beautyWhitening WRITE setBeautyWhitening NOTIFY changed)
    Q_PROPERTY(double microphoneLevel READ microphoneLevel NOTIFY microphoneLevelChanged)
    Q_PROPERTY(QString destinationName READ destinationName NOTIFY changed)
    Q_PROPERTY(QString titleDraft READ titleDraft WRITE setTitleDraft NOTIFY changed)
    Q_PROPERTY(QString frameRateWarning READ frameRateWarning NOTIFY changed)
    Q_PROPERTY(bool countdownEnabled READ countdownEnabled WRITE setCountdownEnabled NOTIFY changed)
    Q_PROPERTY(bool countingDown READ countingDown NOTIFY changed)
    Q_PROPERTY(int countdownSeconds READ countdownSeconds NOTIFY changed)
    Q_PROPERTY(bool floatingCameraPreviewEnabled READ floatingCameraPreviewEnabled WRITE setFloatingCameraPreviewEnabled NOTIFY changed)
    Q_PROPERTY(bool windowCaptureCompactHevc READ windowCaptureCompactHevc WRITE setWindowCaptureCompactHevc NOTIFY changed)
    Q_PROPERTY(bool recordsKeyboardHints READ recordsKeyboardHints WRITE setRecordsKeyboardHints NOTIFY changed)
    Q_PROPERTY(qint64 estimatedOneMinuteBytes READ estimatedOneMinuteBytes NOTIFY changed)
    Q_PROPERTY(qint64 availableDiskBytes READ availableDiskBytes NOTIFY changed)
    Q_PROPERTY(QString storageEstimateText READ storageEstimateText NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool pauseTransitioning READ pauseTransitioning NOTIFY changed)
    Q_PROPERTY(QString elapsedText READ elapsedText NOTIFY elapsedChanged)
    Q_PROPERTY(int markerCount READ markerCount NOTIFY changed)
    Q_PROPERTY(bool canAddMarker READ canAddMarker NOTIFY changed)
    Q_PROPERTY(bool markerShortcutAvailable READ markerShortcutAvailable NOTIFY changed)
    Q_PROPERTY(QVariantMap qualityWarning READ qualityWarning NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage WRITE setErrorMessage NOTIFY changed)
    Q_PROPERTY(QString errorRecovery READ errorRecovery NOTIFY changed)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY changed)
    Q_PROPERTY(QString completedTitle READ completedTitle NOTIFY changed)
    Q_PROPERTY(bool resolvingCompleted READ resolvingCompleted NOTIFY changed)
    Q_PROPERTY(bool canDirectExportRaw READ canDirectExportRaw NOTIFY changed)
    Q_PROPERTY(QString completedPreview READ completedPreview NOTIFY completionPreviewChanged)
    Q_PROPERTY(QString completedMetadata READ completedMetadata NOTIFY completionPreviewChanged)
    Q_PROPERTY(bool completedPreviewLoading READ completedPreviewLoading NOTIFY completionPreviewChanged)
    Q_PROPERTY(QString microphoneNotice READ microphoneNotice NOTIFY microphoneNoticeChanged)
    Q_PROPERTY(QString microphoneNoticeSeverity READ microphoneNoticeSeverity NOTIFY microphoneNoticeChanged)
    Q_PROPERTY(bool takeReviewPlaying READ takeReviewPlaying NOTIFY takeReviewChanged)
    Q_PROPERTY(double takeReviewPosition READ takeReviewPosition NOTIFY takeReviewChanged)
    Q_PROPERTY(double takeReviewDuration READ takeReviewDuration NOTIFY takeReviewChanged)
    Q_PROPERTY(bool takeReviewHasCamera READ takeReviewHasCamera NOTIFY takeReviewChanged)
    Q_PROPERTY(QString preservedTakePath READ preservedTakePath NOTIFY changed)
    Q_PROPERTY(RecorderSelectorBridge *selector READ selector CONSTANT)
    Q_PROPERTY(dogsc::CameraPreviewController *cameraPreview READ cameraPreview CONSTANT)

  public:
    enum class Phase { setup, preparing, recording, finishing, recordingComplete };
    struct Dependencies {
        std::function<QVector<CaptureInputDeviceInfo>()> cameras = CaptureCatalog::cameras;
        std::function<QVector<CaptureInputDeviceInfo>()> microphones = CaptureCatalog::microphones;
        std::function<QVector<CameraCaptureResolution>(const QString &)> cameraResolutions =
            WindowsCameraRecorder::supportedResolutions;
        // Runs off the main thread; nullopt when the camera delivers nothing.
        std::function<std::optional<CameraRuntimeFormat>(const QString &deviceId,
                                                         std::optional<CameraCaptureResolution>)>
            cameraFormatProbe;
        std::function<void(const QString &)> startMicrophoneMonitoring, stopMicrophoneMonitoring;
        std::function<double()> microphoneLevel;
        CaptureSetupProviders setup;
        CameraPreviewController::Dependencies cameraPreview;
        QVector<int> deviceRefreshDelaysMs = {0, 250, 500, 1000, 2000, 3000, 5000};
        bool registersMarkerHotKey = true;
        int countdownTickMs = 1000;
        // Off the main thread: the take's first frame (at most 960 × 540), its
        // duration and its pixel size, for the completion card.
        std::function<CompletionPreview(const QString &recordingPath)> completionPreview;
    };
    RecorderModel(AppPreferences *, QString workingFolder, QObject *parent = nullptr);
    RecorderModel(AppPreferences *, QString workingFolder, Dependencies, QObject *parent = nullptr);
    ~RecorderModel() override;

    Phase phaseValue() const {
        return m_phase;
    }
    QString phase() const;
    QString transitionTitle() const;
    QString mode() const;
    void setMode(const QString &);
    QString selectedSource() const;
    QString confirmedSource() const;
    RecorderStartAvailability startAvailability() const;
    QString startAvailabilityName() const;
    bool canStartRecording() const {
        return startAvailability() == RecorderStartAvailability::ready;
    }
    QVariantList cameras() const;
    QVariantList microphones() const;
    QVariantList cameraResolutions() const;
    QVariantMap configurationMap() const;
    const CaptureConfiguration &configuration() const {
        return m_setup.configuration();
    }
    CaptureSetupController &setup() {
        return m_setup;
    }
    QString cameraFormatLabel() const;
    const std::optional<CameraRuntimeFormat> &cameraRuntimeFormat() const {
        return m_cameraFormat;
    }
    bool cameraMirrored() const {
        return m_cameraMirrored;
    }
    void setCameraMirrored(bool);
    bool cameraStudioOpen() const {
        return m_cameraStudioOpen;
    }
    bool beautyEnabled() const {
        return m_beauty.isEnabled();
    }
    void setBeautyEnabled(bool);
    double beautySmoothing() const {
        return m_beauty.smoothing;
    }
    void setBeautySmoothing(double);
    double beautyWhitening() const {
        return m_beauty.whitening;
    }
    void setBeautyWhitening(double);
    CameraBeautySettings cameraBeauty() const {
        return m_beauty;
    }
    double microphoneLevel() const {
        return m_microphoneLevel;
    }
    QString destinationName() const;
    QString titleDraft() const {
        return m_titleDraft;
    }
    void setTitleDraft(const QString &);
    QString frameRateWarning() const;
    bool countdownEnabled() const;
    void setCountdownEnabled(bool enabled);
    bool countingDown() const {
        return m_countdownSeconds > 0;
    }
    int countdownSeconds() const {
        return m_countdownSeconds;
    }
    bool floatingCameraPreviewEnabled() const;
    void setFloatingCameraPreviewEnabled(bool enabled);
    bool windowCaptureCompactHevc() const;
    void setWindowCaptureCompactHevc(bool enabled);
    bool recordsKeyboardHints() const;
    void setRecordsKeyboardHints(bool enabled);
    qint64 estimatedOneMinuteBytes() const;
    qint64 availableDiskBytes() const {
        return m_setup.readiness().availableDiskBytes.value_or(0);
    }
    QString storageEstimateText() const;
    bool paused() const {
        return m_paused;
    }
    bool pauseTransitioning() const {
        return m_pauseTransitioning;
    }
    double elapsedRecordingTime() const;
    QString elapsedText() const;
    int markerCount() const {
        return int(m_markers.size());
    }
    const QVector<RecordingMarker> &markers() const {
        return m_markers;
    }
    bool canAddMarker() const;
    bool markerShortcutAvailable() const {
        return m_markerShortcutAvailable;
    }
    QVariantMap qualityWarning() const;
    QString errorMessage() const {
        return m_error;
    }
    void setErrorMessage(const QString &);
    QString errorRecovery() const;
    QString projectPath() const {
        return m_completedPath;
    }
    CameraPreviewController *cameraPreview() {
        return &m_cameraPreview;
    }
    RecorderSelectorBridge *selector() {
        return &m_selector;
    }

    Q_INVOKABLE void selectCaptureSource(const QString &source);
    Q_INVOKABLE void rollMode(int step);
    Q_INVOKABLE void openCameraStudio();
    Q_INVOKABLE void leaveCameraStudio();
    Q_INVOKABLE void selectCamera(const QString &id); // empty: no camera
    Q_INVOKABLE void selectCameraCaptureResolution(int width, int height); // 0: automatic
    Q_INVOKABLE void selectMicrophone(const QString &id); // empty: no microphone
    Q_INVOKABLE void setDefaultMicrophoneRecordingEnabled(bool);
    Q_INVOKABLE void setDefaultSystemAudioRecordingEnabled(bool, const QString &scope = {});
    Q_INVOKABLE void setCaptureCodec(const QString &);
    Q_INVOKABLE void setCaptureFrameRate(int fps);
    Q_INVOKABLE void setResolutionLimit(const QString &);
    Q_INVOKABLE void setHidesDesktopFiles(bool enabled);
    Q_INVOKABLE void setHidesDock(bool enabled);
    Q_INVOKABLE void refreshCaptureDevices();
    Q_INVOKABLE void refreshCaptureReadiness();
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void cancelCountdown();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void refreshAudioApps();
    Q_INVOKABLE void selectSystemAudioApp(quint32 processId, const QString &appName,
                                          const QString &scope);
    QVariantList audioApps() const;
    Q_INVOKABLE void toggleRecordingPause();
    Q_INVOKABLE void addRecordingMarker();
    Q_INVOKABLE void restartCurrentRecording();
    Q_INVOKABLE void discardCurrentRecording();
    // The completed take: back to the island, or to the recycle bin.
    Q_INVOKABLE void finishCompletedRecording();
    Q_INVOKABLE void discardCompletedRecording();
    // Moves the take from the working folder into the saved projects, then
    // returns to the island; a failure stays on the completion card.
    Q_INVOKABLE void saveCompletedRecording();
    // Saves, then asks for the editor (editorRequested).
    Q_INVOKABLE void editCompletedRecording();
    // Losslessly copies the recorded raw MP4 directly to the export directory and reveals it.
    Q_INVOKABLE void directExportCompletedRecording();
    // Renames the completed take before saving or entering the editor (v0.4.5).
    Q_INVOKABLE bool renameCompletedRecording(const QString &newTitle);
    QString completedTitle() const {
        return m_completed ? m_completed->project.title : QString();
    }
    bool resolvingCompleted() const {
        return m_resolvingCompleted;
    }
    bool canDirectExportRaw() const;
    QString lastDirectExportPath() const {
        return m_lastDirectExportPath;
    }
    QString completedPreview() const;
    QString completedMetadata() const;
    bool completedPreviewLoading() const {
        return m_completionPreviewLoading;
    }
    QImage completedPreviewImage() const {
        return m_completionPreview.image;
    }
    QString microphoneNotice() const {
        return m_microphoneNotice;
    }
    QString microphoneNoticeSeverity() const {
        return m_microphoneNoticeSeverity;
    }
    Q_INVOKABLE void reportMicrophoneNotice(const QString &message,
                                            const QString &severity = QStringLiteral("warning"));
    Q_INVOKABLE void clearMicrophoneNotice();
    bool takeReviewPlaying() const {
        return m_takeReviewPlaying;
    }
    double takeReviewPosition() const {
        return m_takeReviewPosition;
    }
    double takeReviewDuration() const {
        return m_takeReviewDuration;
    }
    bool takeReviewHasCamera() const {
        return m_takeReviewHasCamera;
    }
    QString preservedTakePath() const {
        return m_preservedTakePath;
    }
    Q_INVOKABLE void toggleTakeReviewPlayback();
    Q_INVOKABLE void seekTakeReview(double seconds);
    Q_INVOKABLE void stopTakeReview();
    // Returns to setup while guaranteeing the completed take stays preserved on disk.
    Q_INVOKABLE void returnToSetupPreservingTake();
    void presentCompletedTakeForReview(const RecordingSession &session,
                                       const RecorderProject &project,
                                       const QString &recordingPath,
                                       double durationSeconds = 0.0);
    // "restart" or "discard": asks first, then abandons the running take.
    Q_INVOKABLE void confirmAbandon(const QString &action);
    // Setup errors become a dialog with the recovery the message calls for.
    void setDialogPresenter(AppDialogPresenter *presenter) {
        m_dialogs = presenter;
    }
    // Opens the Windows privacy page for "webcam" or "microphone".
    std::function<void(const QString &)> openPrivacySettings;
    // Resets the projects folder to its default.
    std::function<void()> useDefaultProjectsFolder;
    // Reveals an exported file in Windows Explorer.
    std::function<void(const QString &)> revealPath;
    // Applies the projects-folder preference after it changed.
    void savedFolderChanged();
    void setRecorderDisplayId(std::function<std::optional<quint32>()>);

  signals:
    void changed();
    void devicesChanged();
    void microphoneLevelChanged();
    void elapsedChanged();
    void chooseProjectsFolderRequested();
    void selectionPresentationStarted(const QString &source);
    void selectionPresentationEnded();
    void focusRestorationRequested();
    void completionPreviewChanged();
    void microphoneNoticeChanged();
    void takeReviewChanged();
    void editorRequested(const QString &projectPath);
    void directExportCompleted(const QString &outputPath);

  private:
    void initialize();
    void setPhase(Phase);
    void setStage(RecorderTransitionStage);
    void applyDeviceCatalog(QVector<CaptureInputDeviceInfo> cameras,
                            QVector<CaptureInputDeviceInfo> microphones);
    void restorePreferredCaptureDevices();
    void selectCameraDevice(const std::optional<CaptureInputDeviceInfo> &, bool clearingError);
    void selectMicrophoneDevice(const std::optional<CaptureInputDeviceInfo> &, bool clearingError);
    void startCameraProbe(const CaptureInputDeviceInfo &, CaptureDeviceOperationToken);
    void refreshCameraResolutions(const std::optional<QString> &deviceId);
    void startMicrophoneMeter(const QString &deviceId);
    void stopMicrophoneMeter();
    void suspendLiveInputs();
    void resumeLiveInputsForSetup();
    // The bubble follows the camera choice in setup and the recorder in a take.
    void updateCameraPreview();
    void applySavedSystemAudioPreference();
    void applyBeauty(const CameraBeautySettings &);
    void beginCaptureNow();
    std::optional<CaptureInputDeviceInfo> preferredStudioCamera() const;
    void finishRecording(RecordingSessionController::Finished);
    void handleUnexpectedStop(const QUuid &runId, const QString &message);
    void abandon(bool restart);
    void sampleQuality();
    void presentErrorDialog();
    void persistCompletedRecording(bool thenEdit);
    void appendCompletedError(const QString &);
    void loadCompletionPreview();
    void waitForCompletionPreview(int timeoutMs = 1500);
    QPointer<AppDialogPresenter> m_dialogs;
    bool m_errorDialogShown = false;

    QPointer<AppPreferences> m_preferences;
    QString m_workingFolder;
    Dependencies m_dependencies;
    // Outlives the camera recorder, whose thread feeds it.
    CameraPreviewController m_cameraPreview;
    WindowsScreenRecorder m_screen;
    WindowsCameraRecorder m_camera;
    WindowsMicrophoneRecorder m_microphone;
    PointerEventRecorder m_pointer;
    RecordingSessionController m_controller;
    RecorderSelectorBridge m_selector;
    CaptureSetupController m_setup;
    CaptureDeviceLifecycle m_deviceLifecycle;
    RecordingMarkerHotKey m_markerHotKey;
    QThreadPool m_pool;
    QTimer m_heartbeat, m_clock, m_levelTimer, m_qualityTimer, m_countdownTimer;
    int m_countdownSeconds = 0;
    Phase m_phase = Phase::setup;
    RecorderTransitionStage m_stage = RecorderTransitionStage::idle;
    QString m_mode = QStringLiteral("display");
    QVector<CaptureInputDeviceInfo> m_cameras, m_microphones;
    QVector<CameraCaptureResolution> m_cameraResolutions;
    std::optional<QString> m_cameraResolutionDeviceId;
    std::optional<CameraRuntimeFormat> m_cameraFormat;
    bool m_cameraMirrored = true;
    bool m_cameraStudioOpen = false;
    std::optional<QString> m_cameraBeforeStudioId;
    std::optional<CameraCaptureResolution> m_resolutionBeforeStudio;
    CameraBeautySettings m_beauty;
    double m_microphoneLevel = 0;
    std::optional<QString> m_monitoredMicrophone;
    QString m_titleDraft;
    bool m_paused = false, m_pauseTransitioning = false, m_stopRequestedDuringPause = false;
    QElapsedTimer m_elapsed;
    qint64 m_pausedMilliseconds = 0, m_pauseStartedAt = 0;
    std::optional<QUuid> m_runId;
    QVector<RecordingMarker> m_markers;
    bool m_markerShortcutAvailable = false;
    RecordingQualityWarningMonitor m_quality;
    QString m_error, m_completedPath, m_lastDirectExportPath, m_preservedTakePath;
    QString m_microphoneNotice, m_microphoneNoticeSeverity;
    QTimer m_takeReviewTimer;
    bool m_takeReviewPlaying = false, m_takeReviewHasCamera = false;
    double m_takeReviewPosition = 0.0, m_takeReviewDuration = 0.0;
    std::optional<RecordingSessionController::Finished> m_completed;
    bool m_resolvingCompleted = false, m_directExportingCompleted = false,
         m_completionPreviewLoading = false;
    CompletionPreview m_completionPreview;
    quint64 m_completionPreviewSerial = 0;
    quint64 m_catalogGeneration = 0;
    struct CompletionPreviewGate {
        std::mutex mutex;
        std::condition_variable cv;
        int inFlight = 0;
    };
    std::shared_ptr<CompletionPreviewGate> m_completionPreviewGate =
        std::make_shared<CompletionPreviewGate>();
};
} // namespace dogsc
