// Ports EditorInspectorView.swift, EditorBackgroundInspector.swift,
// EditorOverlayInspector.swift, EditorFocusEffectInspector.swift,
// MotionInspectorViews.swift, EditorInspectorMediaControls.swift,
// and EditorScenePresets.swift into a QML-facing controller.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorStylePresetStore.h"
#include "EditorTimelineController.h"
#include "editor/AppPreferences.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/EditorStore.h"
#include "platform/windows/SystemWallpaperLibrary.h"
#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

namespace dogsc {

class EditorWindowController;

class EditorInspectorController : public QObject {
    Q_OBJECT

    // Header & sub-navigation
    Q_PROPERTY(QString headerTitle READ headerTitle NOTIFY stateChanged)
    Q_PROPERTY(QString headerScope READ headerScope NOTIFY stateChanged)
    Q_PROPERTY(QString activePanel READ activePanel NOTIFY stateChanged)
    Q_PROPERTY(bool showsFrameSubNav READ showsFrameSubNav NOTIFY stateChanged)
    Q_PROPERTY(QString frameSubTab READ frameSubTab WRITE setFrameSubTab NOTIFY navChanged)
    Q_PROPERTY(QString motionMode READ motionMode WRITE setMotionMode NOTIFY navChanged)
    Q_PROPERTY(QString backgroundTab READ backgroundTab WRITE setBackgroundTab NOTIFY navChanged)
    Q_PROPERTY(bool showsBackgroundBlurFooter READ showsBackgroundBlurFooter NOTIFY stateChanged)

    // Crop inspector
    Q_PROPERTY(QVariantMap cropInfo READ cropInfo NOTIFY stateChanged)

    // Frame: Background, Layout, Mockup, Effects
    Q_PROPERTY(QVariantMap canvas READ canvasMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantList builtInSceneLooks READ builtInSceneLooksList CONSTANT)
    Q_PROPERTY(QVariantList wallpaperGroups READ wallpaperGroups NOTIFY wallpapersChanged)
    Q_PROPERTY(QVariantList wallpaperVideoGroups READ wallpaperVideoGroups NOTIFY wallpapersChanged)
    Q_PROPERTY(bool wallpapersLoading READ wallpapersLoading NOTIFY wallpapersChanged)
    Q_PROPERTY(bool capturingDesktopWallpaper READ capturingDesktopWallpaper NOTIFY wallpapersChanged)
    Q_PROPERTY(QString desktopWallpaperCaptureStatus READ desktopWallpaperCaptureStatus NOTIFY wallpapersChanged)
    Q_PROPERTY(QString currentDesktopIssue READ currentDesktopIssue NOTIFY wallpapersChanged)
    Q_PROPERTY(QString selectedWallpaperPath READ selectedWallpaperPath NOTIFY stateChanged)

    // Contextual: Primary Segment / Mosaic / Sticker / Animation
    Q_PROPERTY(QVariantMap primarySegment READ primarySegmentMap NOTIFY primarySegmentChanged)
    Q_PROPERTY(QVariantMap mosaic READ mosaicMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap sticker READ stickerMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap animation READ animationMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantList motionEditableTexts READ motionEditableTexts NOTIFY stateChanged)
    Q_PROPERTY(QVariantList motionColorSwatches READ motionColorSwatches NOTIFY stateChanged)
    Q_PROPERTY(bool webView2Available READ webView2Available CONSTANT)
    Q_PROPERTY(QString webView2MissingHint READ webView2MissingHint CONSTANT)
    Q_PROPERTY(QString webView2DownloadUrl READ webView2DownloadUrl CONSTANT)

    // Opening
    Q_PROPERTY(QVariantMap opening READ openingMap NOTIFY stateChanged)

    // Motion: Zoom & Screen 3D
    Q_PROPERTY(QVariantMap zoom READ zoomMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap screenMotion READ screenMotionMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap motionDefaults READ motionDefaultsMap NOTIFY stateChanged)

    // Cursor
    Q_PROPERTY(QVariantMap cursor READ cursorMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantList cursorAssets READ cursorAssetsList CONSTANT)

    // Camera & Camera Motion & Camera Sync
    Q_PROPERTY(QVariantMap camera READ cameraMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap cameraMotion READ cameraMotionMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap cameraSync READ cameraSyncMap NOTIFY cameraSyncChanged)
    Q_PROPERTY(QVariantList cameraLayoutPresets READ cameraLayoutPresetsList NOTIFY presetsChanged)

    // Audio & Subtitles
    Q_PROPERTY(QVariantMap audio READ audioMap NOTIFY audioChanged)
    Q_PROPERTY(QVariantList interactionSoundVoices READ interactionSoundVoices CONSTANT)
    Q_PROPERTY(QString auditioningVoice READ auditioningVoice NOTIFY auditionChanged)
    Q_PROPERTY(double auditionProgress READ auditionProgress NOTIFY auditionChanged)
    Q_PROPERTY(QVariantMap videoClip READ videoClipMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap audioClip READ audioClipMap NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap subtitle READ subtitleMap NOTIFY stateChanged)

    // Scene / Style Presets
    Q_PROPERTY(QVariantList stylePresets READ stylePresetsList NOTIFY presetsChanged)
    Q_PROPERTY(QString activeStylePresetId READ activeStylePresetId NOTIFY presetsChanged)
    Q_PROPERTY(QString activeStylePresetName READ activeStylePresetName NOTIFY presetsChanged)
    Q_PROPERTY(QString defaultStylePresetId READ defaultStylePresetId NOTIFY presetsChanged)
    Q_PROPERTY(bool scenePresetIsModified READ scenePresetIsModified NOTIFY presetsChanged)

    // Phase 13: Multi-selection homogeneous batch inspector properties
    Q_PROPERTY(QString batchSelectionKind READ batchSelectionKind NOTIFY stateChanged)
    Q_PROPERTY(int batchSelectionCount READ batchSelectionCount NOTIFY stateChanged)

  public:
    explicit EditorInspectorController(EditorWindowController *owner, AppPreferences *preferences,
                                       EditorStylePresetStore presetStore = EditorStylePresetStore{},
                                       SystemWallpaperRoots wallpaperRoots = SystemWallpaperRoots::windows(),
                                       QObject *parent = nullptr);
    ~EditorInspectorController() override;

    void bind(EditorStore *store, EditorMediaSession *media, EditorPlaybackController *playback,
              EditorTimelineController *timeline, QString packagePath);
    void unbind();
    void notifyProjectOrSelectionChanged();

    EditorStylePresetStore &presetStore() {
        return m_presetStore;
    }

    // Header & routing
    QString headerTitle() const;
    QString headerScope() const;
    QString activePanel() const;
    bool showsFrameSubNav() const;
    QString frameSubTab() const {
        return m_frameSubTab;
    }
    void setFrameSubTab(const QString &tab);
    QString motionMode() const {
        return m_motionMode;
    }
    void setMotionMode(const QString &mode);
    QString backgroundTab() const {
        return m_backgroundTab;
    }
    void setBackgroundTab(const QString &tab);
    bool showsBackgroundBlurFooter() const;

    // Read models
    QVariantMap cropInfo() const;
    QVariantMap canvasMap() const;
    QVariantList builtInSceneLooksList() const;
    QVariantList wallpaperGroups() const;
    QVariantList wallpaperVideoGroups() const;
    bool wallpapersLoading() const;
    bool capturingDesktopWallpaper() const {
        return m_capturingDesktopWallpaper;
    }
    QString desktopWallpaperCaptureStatus() const {
        return m_desktopWallpaperCaptureStatus;
    }
    QString currentDesktopIssue() const;
    QString selectedWallpaperPath() const;
    QVariantMap primarySegmentMap() const;
    QVariantMap mosaicMap() const;
    QVariantMap stickerMap() const;
    QVariantMap animationMap() const;
    bool webView2Available() const;
    QString webView2MissingHint() const;
    QString webView2DownloadUrl() const;
    QVariantMap openingMap() const;
    QVariantMap zoomMap() const;
    QVariantMap screenMotionMap() const;
    QVariantMap motionDefaultsMap() const;
    QVariantMap cursorMap() const;
    QVariantList cursorAssetsList() const;
    QVariantMap cameraMap() const;
    QVariantMap cameraMotionMap() const;
    QVariantMap cameraSyncMap() const;
    QVariantList cameraLayoutPresetsList() const;
    QVariantMap audioMap() const;
    QVariantList interactionSoundVoices() const;
    QString auditioningVoice() const {
        return m_auditioningVoice;
    }
    double auditionProgress() const {
        return m_auditionProgress;
    }

    // Style presets
    QVariantList stylePresetsList() const;
    QString activeStylePresetId() const {
        return m_activePresetId;
    }
    QString activeStylePresetName() const;
    QString defaultStylePresetId() const {
        return m_defaultPresetId;
    }
    bool scenePresetIsModified() const;

    // Continuous interaction lifecycle (one drag = one undo step)
    Q_INVOKABLE void beginContinuousEdit(const QString &scope);
    Q_INVOKABLE void commitContinuousEdit(const QString &actionName);
    Q_INVOKABLE void cancelContinuousEdit();

    // Wallpaper catalog
    Q_INVOKABLE void loadWallpapersIfNeeded();
    Q_INVOKABLE void refreshWallpapers();
    Q_INVOKABLE void selectSystemWallpaper(const QString &path, bool isVideo);
    Q_INVOKABLE void captureCurrentDesktopWallpaperStatic();
    Q_INVOKABLE void captureCurrentDesktopWallpaperDynamic();
    Q_INVOKABLE void chooseCustomWallpaperUrl(const QUrl &url);
    Q_INVOKABLE void chooseCustomWallpaperFile(const QString &filePath);
    Q_INVOKABLE void selectBackgroundPattern(const QString &presetName);
    Q_INVOKABLE void selectDynamicBackground(const QString &presetName);

    // Canvas & Frame layout / mockup
    Q_INVOKABLE void setCanvasNumber(const QString &field, double value, bool live,
                                     const QString &actionName);
    Q_INVOKABLE void setCanvasPosition(double x, double y, bool live);
    Q_INVOKABLE void resetScreenLayout();
    Q_INVOKABLE void setCanvasBorderColor(const QString &hex, bool live);
    Q_INVOKABLE void setScreenFrameStyle(const QString &styleId);
    Q_INVOKABLE void resetScreenFrameDefaults();
    Q_INVOKABLE void setScreenFrameText(const QString &field, const QString &text);

    // Screen optics, lens textures, picture color & built-in scene looks
    Q_INVOKABLE void applyBuiltInSceneLook(const QString &lookId);
    Q_INVOKABLE void setPictureColorLook(const QString &lookId);
    Q_INVOKABLE void setPictureColorNumber(const QString &field, double value, bool live,
                                           const QString &actionName);
    Q_INVOKABLE void resetPictureColor();
    Q_INVOKABLE void setScreenLensScope(const QString &scopeId);
    Q_INVOKABLE void setScreenLensTexture(const QString &textureId);
    Q_INVOKABLE void setScreenLensBool(const QString &field, bool value, const QString &actionName);
    Q_INVOKABLE void setScreenLensNumber(const QString &field, double value, bool live,
                                         const QString &actionName);
    Q_INVOKABLE void resetScreenLens();
    Q_INVOKABLE void addScreenEffectClipAtPlayhead();
    Q_INVOKABLE void deleteScreenEffectClip(const QString &clipId);

    // Crop numeric steppers
    Q_INVOKABLE void setCropEdgePixels(const QString &edge, int pixels);
    Q_INVOKABLE void adjustCropEdgePixels(const QString &edge, int delta);
    Q_INVOKABLE bool setCropEdgeText(const QString &edge, const QString &text);

    // Primary segment inspector actions
    Q_INVOKABLE void setSelectedSegmentRate(double rate);
    Q_INVOKABLE void splitSelectedSegment();
    Q_INVOKABLE void restoreSelectedSegmentGap(const QString &which);
    Q_INVOKABLE void mergeSelectedSegmentWithNext();
    Q_INVOKABLE void deleteSelectedSegment();
    Q_INVOKABLE void enableSelectedSegmentSceneStyle();
    Q_INVOKABLE void resetSelectedSegmentSceneStyle();
    Q_INVOKABLE void setSelectedSegmentStyleNumber(const QString &field, double value, bool live,
                                                   const QString &actionName);
    Q_INVOKABLE void setSelectedSegmentCameraHidden(bool hidden);
    Q_INVOKABLE void setSelectedSegmentTransition(const QString &kind, double duration);
    Q_INVOKABLE void rotateSelectedSegment(int deltaTurns);
    Q_INVOKABLE void setSelectedSegmentLevel(double degrees, bool live);
    Q_INVOKABLE void resetSelectedSegmentRotation();

    // Mosaic inspector
    Q_INVOKABLE void setMosaicStyle(const QString &style);
    Q_INVOKABLE void setMosaicTransitionStyle(const QString &style);
    Q_INVOKABLE void setMosaicNumber(const QString &field, double value, bool live,
                                     const QString &actionName);
    Q_INVOKABLE void setMosaicCenter(double x, double y, bool live);
    Q_INVOKABLE void removeSelectedOverlay();

    // Sticker inspector
    Q_INVOKABLE void setStickerNumber(const QString &field, double value, bool live,
                                      const QString &actionName);
    Q_INVOKABLE void setStickerPosition(double x, double y, bool live);
    Q_INVOKABLE void setStickerBool(const QString &field, bool value, const QString &actionName);
    Q_INVOKABLE void setStickerBorderColor(const QString &hex, bool live);
    Q_INVOKABLE void setStickerAnimationCurve(const QString &curve);
    Q_INVOKABLE void setStickerAnimation(const QString &preset, bool isExit);
    Q_INVOKABLE void moveStickerLayer(const QString &move);

    // Opening inspector
    Q_INVOKABLE void setOpeningEnabled(bool enabled);
    Q_INVOKABLE void setOpeningPreset(const QString &preset);
    Q_INVOKABLE void setOpeningCurve(const QString &curve);
    Q_INVOKABLE void setOpeningNumber(const QString &field, double value, bool live,
                                      const QString &actionName);
    Q_INVOKABLE void toggleOpeningElement(const QString &elementId);
    Q_INVOKABLE void moveOpeningElement(const QString &elementId, int offset);
    Q_INVOKABLE void previewOpening();

    // Zoom & Screen 3D inspector
    Q_INVOKABLE void setZoomOrigin(const QString &origin);
    Q_INVOKABLE void setZoomPaceMode(const QString &mode);
    Q_INVOKABLE void setZoomNumber(const QString &field, double value, bool live,
                                   const QString &actionName);
    Q_INVOKABLE void setZoomFocus(double x, double y, bool live);
    Q_INVOKABLE void centerZoomFocus();
    Q_INVOKABLE void applySelectedZoomScaleToAll();
    Q_INVOKABLE void deleteSelectedZoom();
    Q_INVOKABLE void setFocusEffectEnabled(bool enabled);
    Q_INVOKABLE void setFocusEffectTarget(const QString &target);
    Q_INVOKABLE void setFocusEffectCenter(double x, double y, bool live);
    Q_INVOKABLE void setFocusEffectNumber(const QString &field, double value, bool live);
    Q_INVOKABLE void addScreenMotionAtPlayhead();
    Q_INVOKABLE void setScreenMotionOrigin(const QString &origin);
    Q_INVOKABLE void setScreenMotionDynamicTilt(bool enabled);
    Q_INVOKABLE void setScreenMotionPaceMode(const QString &mode);
    Q_INVOKABLE void setScreenMotionPosition(double x, double y, bool live);
    Q_INVOKABLE void setScreenMotionTilt(double rotX, double rotY, bool live);
    Q_INVOKABLE void setScreenMotionNumber(const QString &field, double value, bool live,
                                           const QString &actionName);
    Q_INVOKABLE void returnToScreenBase();
    Q_INVOKABLE void deleteSelectedScreenMotion();
    Q_INVOKABLE void saveSelectedScreenMotionAsDefault();
    Q_INVOKABLE void clearDefaultScreenMotion();
    Q_INVOKABLE void setMotionNumber(const QString &field, double value, bool live,
                                     const QString &actionName);
    Q_INVOKABLE void setCursorMotionStyle(const QString &style);

    // Cursor inspector
    Q_INVOKABLE void setCursorAsset(const QString &assetId);
    Q_INVOKABLE void setCursorNumber(const QString &field, double value, bool live,
                                     const QString &actionName);
    Q_INVOKABLE void setCursorVisible(bool visible);
    Q_INVOKABLE void setCursorPressesOnClick(bool presses);
    Q_INVOKABLE void setCursorHideWhenIdle(bool hide);
    Q_INVOKABLE void saveCursorStyleAsDefault();
    Q_INVOKABLE void adjustCursorTimingMs(int deltaMs);
    Q_INVOKABLE void resetCursorTiming();
    Q_INVOKABLE void setCursorClickStyle(const QString &style);
    Q_INVOKABLE void setCursorClickColor(const QString &hex, bool live);
    Q_INVOKABLE void resetCursorClickColor();
    Q_INVOKABLE void setKeyboardHintsVisible(bool visible);
    Q_INVOKABLE void setKeyboardHintsNumber(const QString &field, double value, bool live,
                                            const QString &actionName);

    // Camera & Camera Motion & Camera Sync
    Q_INVOKABLE void setCameraVisible(bool visible);
    Q_INVOKABLE void setCameraShape(const QString &shape);
    Q_INVOKABLE void setCameraPosition(double x, double y, bool live);
    Q_INVOKABLE void setCameraContentPosition(double x, double y, bool live);
    Q_INVOKABLE void resetCameraFraming();
    Q_INVOKABLE void setCameraNumber(const QString &field, double value, bool live,
                                     const QString &actionName);
    Q_INVOKABLE void setCameraMirrored(bool mirrored);
    Q_INVOKABLE void addCameraMotionAtPlayhead();
    Q_INVOKABLE void insertCameraLayoutPreset(const QString &kind);
    Q_INVOKABLE void saveCameraLayoutPreset(const QString &name);
    Q_INVOKABLE void applyCameraLayoutPreset(const QString &id);
    Q_INVOKABLE void deleteCameraLayoutPreset(const QString &id);
    Q_INVOKABLE void setCameraMotionVisible(bool visible);
    Q_INVOKABLE void setCameraMotionLayout(const QString &layout);
    Q_INVOKABLE void setCameraMotionShape(const QString &shape);
    Q_INVOKABLE void setCameraMotionPosition(double x, double y, bool live);
    Q_INVOKABLE void setCameraMotionNumber(const QString &field, double value, bool live,
                                           const QString &actionName);
    Q_INVOKABLE void returnToCameraBase();
    Q_INVOKABLE void deleteSelectedCameraMotion();
    Q_INVOKABLE void adjustCameraSyncMs(int deltaMs);
    Q_INVOKABLE void adjustCameraSyncFrames(int frames);
    Q_INVOKABLE void resetCameraSync();
    Q_INVOKABLE void adjustCameraAnchorMs(int deltaMs);
    Q_INVOKABLE void removeCameraAnchorAtPlayhead();

    // Audio inspector
    Q_INVOKABLE void setAudioVolume(bool microphone, double value, bool live);
    Q_INVOKABLE void setAudioMuted(bool microphone, bool muted);
    Q_INVOKABLE void seekSelectedAudioSegment();
    Q_INVOKABLE void resetSelectedSegmentAudio();
    Q_INVOKABLE void setInteractionSoundVoice(const QString &category, const QString &voiceId);
    Q_INVOKABLE void setInteractionSoundVolume(const QString &category, double value, bool live);
    Q_INVOKABLE void startInteractionSoundAudition(const QString &voiceKey);
    Q_INVOKABLE void stopInteractionSoundAudition();
    QVariantMap videoClipMap() const;
    QVariantMap audioClipMap() const;
    QVariantMap subtitleMap() const;
    Q_INVOKABLE void setVideoClipNumber(const QString &field, double value, bool live,
                                        const QString &actionName);
    Q_INVOKABLE void setVideoClipPosition(double x, double y, bool live);
    Q_INVOKABLE void setVideoClipAboveCamera(bool aboveCamera);
    Q_INVOKABLE void rotateVideoClip(int deltaTurns);
    Q_INVOKABLE void setVideoClipLevel(double degrees, bool live);
    Q_INVOKABLE void resetVideoClipRotation();
    Q_INVOKABLE void setSelectedAudioClipNumber(const QString &field, double value, bool live,
                                                const QString &actionName);
    Q_INVOKABLE void setSelectedAudioClipMuted(bool muted);
    Q_INVOKABLE void setSelectedAudioClipDucksUnderSpeech(bool ducks);
    QVariantList motionEditableTexts() const;
    QVariantList motionColorSwatches() const;
    Q_INVOKABLE bool updateSelectedTitleSpec(const QVariantMap &patch);
    Q_INVOKABLE void setAnimationText(const QString &title, const QString &subtitle,
                                      const QString &badgeText);
    Q_INVOKABLE void setAnimationTemplate(const QString &templateId);
    Q_INVOKABLE void setAnimationHtmlSource(const QString &htmlSource);
    Q_INVOKABLE void applyAnimationHtmlPreset(const QString &preset);
    Q_INVOKABLE bool updateMotionText(const QString &paramId, const QString &text);
    Q_INVOKABLE bool updateMotionColorSwatch(const QString &swatchId, const QString &hexColor);
    Q_INVOKABLE void setAnimationNumber(const QString &field, double value, bool live,
                                        const QString &actionName);
    Q_INVOKABLE void setAnimationPosition(double x, double y, bool live);
    Q_INVOKABLE void setAnimationColor(const QString &field, const QString &hex, bool live);
    Q_INVOKABLE void setAnimationAboveCamera(bool aboveCamera);
    Q_INVOKABLE void setSelectedSubtitleText(const QString &text,
                                             const QString &secondaryText = QString());
    Q_INVOKABLE void setSubtitleStyleNumber(const QString &field, double value, bool live,
                                            const QString &actionName);
    Q_INVOKABLE void setSubtitleStyleString(const QString &field, const QString &value,
                                            const QString &actionName);
    Q_INVOKABLE void setSubtitleStyleBool(const QString &field, bool value,
                                          const QString &actionName);
    Q_INVOKABLE void setSubtitleStyleColor(const QString &field, const QString &hex, bool live);

    // Scene / Style Presets
    Q_INVOKABLE QString nextStylePresetName() const;
    Q_INVOKABLE bool isStylePresetNameConflicting(const QString &name,
                                                  const QString &updatingId = {}) const;
    Q_INVOKABLE bool saveStylePreset(const QString &name, const QString &updatingId = {});
    Q_INVOKABLE bool applyStylePreset(const QString &presetId);
    Q_INVOKABLE void deleteStylePreset(const QString &presetId);
    Q_INVOKABLE void setDefaultStylePreset(const QString &presetId);

    // Phase 13: Multi-selection batch inspector editing
    QString batchSelectionKind() const;
    int batchSelectionCount() const;
    Q_INVOKABLE int applyBatchProperty(const QString &propertyKey, const QVariant &value);

  signals:
    void stateChanged();
    void primarySegmentChanged();
    void cameraSyncChanged();
    void audioChanged();
    void navChanged();
    void wallpapersChanged();
    void presetsChanged();
    void auditionChanged();
    void errorOccurred(const QString &message);

  private:
    const RecorderProject *previewProject() const;
    const RecorderProject *committedProject() const;
    double fullSourceDuration() const;
    double outputDuration() const;
    double playbackTime() const;
    std::optional<QString> selectedPrimarySegmentId() const;
    void onPlaybackTimeChanged();
    void syncSubNavigationWithSelection();
    void syncBackgroundTabWithProject();
    void performCommand(const ProjectCommand &cmd, const QString &actionName);
    void mutateCanvas(const std::function<void(CanvasStyle &)> &fn, bool live,
                      const QString &actionName);
    void mutateCamera(const std::function<void(CameraStyle &)> &fn, bool live,
                      const QString &actionName);
    void mutateCursor(const std::function<void(CursorStyle &)> &fn, bool live,
                      const QString &actionName);
    void mutateMotion(const std::function<void(MotionStyle &)> &fn, bool live,
                      const QString &actionName);
    void mutateOpening(const std::function<void(OpeningSequence &)> &fn, bool live,
                       const QString &actionName);
    void mutateTimelineSelection(const std::function<void(ProjectTimeline &)> &fn, bool live,
                                 const QString &actionName);
    QVariantList groupListToVariant(const QVector<SystemWallpaperGroup> &groups) const;

    QPointer<EditorWindowController> m_owner;
    QPointer<AppPreferences> m_preferences;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_media;
    QPointer<EditorPlaybackController> m_playback;
    QPointer<EditorTimelineController> m_timeline;
    QString m_packagePath;

    QString m_frameSubTab = QStringLiteral("background");
    QString m_motionMode = QStringLiteral("zoom");
    QString m_backgroundTab = QStringLiteral("wallpaper");

    std::unique_ptr<SystemWallpaperCatalog> m_wallpapers;
    EditorStylePresetStore m_presetStore;
    QVector<EditorStylePreset> m_presets;
    QString m_activePresetId;
    std::optional<EditorStylePreset> m_activePresetSnapshot;
    QString m_defaultPresetId;
    QVector<SavedCameraLayoutPreset> m_cameraLayoutPresets;

    QString m_auditioningVoice;
    double m_auditionProgress = 0.0;
    QByteArray m_auditionWavBuffer;
    QTimer *m_auditionTimer = nullptr;
    double m_auditionDurationMs = 420.0;
    qint64 m_auditionStartMs = 0;

    bool m_capturingDesktopWallpaper = false;
    QString m_desktopWallpaperCaptureStatus;
    std::shared_ptr<std::atomic<bool>> m_desktopCaptureCancel = std::make_shared<std::atomic<bool>>(false);

    bool m_hasCachedPlaybackState = false;
    bool m_cachedPrimaryCanSplit = false;
    bool m_cachedAudioOutsideSeg = false;
    bool m_cachedCamSyncHasSourceTime = false;
    bool m_cachedCamSyncHasAnchor = false;
    int m_cachedCamSyncTotalMs = 0;
};

} // namespace dogsc
