// Multi-track timeline presentation, magnetic snap, clip editing math,
// waveform/filmstrip loading and QML bridge for U3-B.
// Ports DogSCApp/EditorTimelineView.swift, EditorTimelineMagneticSnap.swift,
// EditorTimelineTrackVisibility.swift, EditorTimelineZoomTransport.swift,
// EditorTimelineRecordingMarkers.swift, EditorTimelineAuthoredOrder.swift and
// RecorderCore/EditorTimeline.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/AppPreferences.h"
#include "editor/EditorMediaSession.h"
#include "editor/EditorPlaybackController.h"
#include "editor/EditorStore.h"
#include "editor/TimelineFilmstrip.h"
#include "editor/TimelinePresentation.h"
#include "editor/TimelineWaveform.h"
#include "export/TimelinePreviewCache.h"
#include <QColor>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <memory>
#include <optional>
namespace dogsc {

// Ruler tick calculation (EditorTimelineRulerPresentation).
struct TimelineRulerTick {
    double time = 0.0;
    bool isMajor = false;
    bool operator==(const TimelineRulerTick &) const = default;
};
struct TimelineRulerScaleLayer {
    double majorStep = 1.0;
    double opacity = 1.0;
    bool operator==(const TimelineRulerScaleLayer &) const = default;
};
namespace EditorTimelineRuler {
double majorStep(double duration, double width, double targetSpacing = 128.0);
QVector<TimelineRulerScaleLayer> scaleLayers(double duration, double width,
                                             double targetSpacing = 128.0);
QVector<TimelineRulerTick> visibleTicks(double majorStep, double duration, double width,
                                        double visibleStart, double visibleEnd,
                                        double guardBand = 80.0);
} // namespace EditorTimelineRuler

// Gesture-local magnetic snap (EditorTimelineMagneticSnap.swift).
class EditorTimelineMagneticSnap {
  public:
    std::optional<double> targetTime() const {
        return m_targetTime;
    }
    void reset();
    double resolve(double proposed, const QVector<double> &offsets, const QVector<double> &initial,
                   double pointsPerSecond, bool shiftBypass,
                   const std::function<QVector<double>()> &targets);
    void validate(const QVector<double> &edges);

  private:
    void release();
    std::optional<double> m_targetTime;
    std::optional<QVector<double>> m_candidates;
    double m_heldOffset = 0.0;
    QVector<double> m_suppressed;
};

// Zoom & motion clip timeline math (RecorderCore/EditorTimeline.swift +
// EditorMotionTimelinePresentation + EditorTimelineAuthoredOrder).
enum class TimelineEdgeMode { move, leading, trailing };
struct MotionTimelineBounds {
    double previousEnd = 0.0;
    double previousClear = 0.0;
    double nextStart = 0.0;
};
namespace EditorTimelineMath {
std::optional<ZoomClip> fitZoomClip(double start, double end, const QVector<ZoomClip> &existing,
                                    double duration, double scale = 1.6,
                                    CompositionPoint focus = {0.5, 0.5},
                                    ZoomOrigin origin = ZoomOrigin::manual,
                                    ZoomEasingPreset easing = ZoomEasingPreset::cubic,
                                    double transitionDuration = 0.7);
ZoomClip movingZoomClip(const ZoomClip &origin, double proposedStart,
                        const QVector<ZoomClip> &existing, double duration,
                        double defaultExit = 0.7);
ZoomClip resizingZoomClip(const ZoomClip &origin, bool leading, double proposedEdge,
                          const QVector<ZoomClip> &existing, double duration,
                          double defaultExit = 0.7);
QVector<ZoomClip> exitNormalizations(const QString &editedId, const QVector<ZoomClip> &clips,
                                     double defaultExit = 0.7);
std::optional<std::pair<ZoomClip, ZoomClip>> splitZoomClip(const ZoomClip &clip, double atTime,
                                                           double minimumDuration = 0.16);
TransitionTiming adjustedMotionTiming(const TransitionTiming &original, TimelineEdgeMode mode,
                                      double delta, const MotionTimelineBounds &bounds,
                                      double timelineDuration);
std::optional<std::pair<TransitionTiming, TransitionTiming>>
splitMotionTiming(const TransitionTiming &timing, double atTime, double minimumDuration = 0.16);
void normalizeZoomOrder(QVector<ZoomClip> &);
void normalizeScreenMotionOrder(QVector<ScreenMotionClip> &);
void normalizeCameraMotionOrder(QVector<CameraMotionClip> &);
} // namespace EditorTimelineMath

class VoiceoverRecorderBackend {
  public:
    virtual ~VoiceoverRecorderBackend() = default;
    virtual bool start(const QString &outputPath, QString *errorOut) = 0;
    virtual double currentPeakLevel() const = 0;
    virtual void stop() = 0;
};

class EditorTimelineController : public QObject {
    Q_OBJECT
    Q_PROPERTY(double duration READ duration NOTIFY timelineChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY zoomChanged)
    Q_PROPERTY(bool snappingEnabled READ snappingEnabled WRITE setSnappingEnabled NOTIFY preferencesChanged)
    Q_PROPERTY(bool hoverPreviewEnabled READ hoverPreviewEnabled WRITE setHoverPreviewEnabled NOTIFY preferencesChanged)
    Q_PROPERTY(bool usesWaveformClips READ usesWaveformClips WRITE setUsesWaveformClips NOTIFY preferencesChanged)
    Q_PROPERTY(bool labelsCollapsed READ labelsCollapsed WRITE setLabelsCollapsed NOTIFY preferencesChanged)

    Q_PROPERTY(bool showsZoomTrack READ showsZoomTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsScreenMotionTrack READ showsScreenMotionTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsCameraMotionTrack READ showsCameraMotionTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsOverlayTrack READ showsOverlayTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsAudioTrack READ showsAudioTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsSubtitleTrack READ showsSubtitleTrack NOTIFY visibilityChanged)
    Q_PROPERTY(bool showsCameraSyncTrack READ showsCameraSyncTrack NOTIFY visibilityChanged)
    Q_PROPERTY(int visibleOptionalTrackCount READ visibleOptionalTrackCount NOTIFY visibilityChanged)
    Q_PROPERTY(bool hasAudioWaveforms READ hasAudioWaveforms NOTIFY timelineChanged)
    Q_PROPERTY(bool hasCameraTrack READ hasCameraTrack NOTIFY timelineChanged)

    Q_PROPERTY(QVariantList primarySegments READ primarySegments NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList cutSeams READ cutSeams NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList zoomClips READ zoomClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList screenMotionClips READ screenMotionClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList cameraMotionClips READ cameraMotionClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList overlayClips READ overlayClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList screenEffectClips READ screenEffectClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList keyboardHintClips READ keyboardHintClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList audioClips READ audioClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList subtitleClips READ subtitleClips NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList cameraSyncAnchors READ cameraSyncAnchors NOTIFY timelineChanged)
    Q_PROPERTY(QString selectedCameraSyncAnchorId READ selectedCameraSyncAnchorId NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(QVariantList recordingMarkers READ recordingMarkers NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList overviewMarkers READ overviewMarkers NOTIFY timelineChanged)
    Q_PROPERTY(int zoomCount READ zoomCount NOTIFY timelineChanged)
    Q_PROPERTY(int screenMotionCount READ screenMotionCount NOTIFY timelineChanged)
    Q_PROPERTY(int cameraMotionCount READ cameraMotionCount NOTIFY timelineChanged)
    Q_PROPERTY(int overlayCount READ overlayCount NOTIFY timelineChanged)
    Q_PROPERTY(int screenEffectCount READ screenEffectCount NOTIFY timelineChanged)
    Q_PROPERTY(int keyboardHintCount READ keyboardHintCount NOTIFY timelineChanged)
    Q_PROPERTY(int audioClipCount READ audioClipCount NOTIFY timelineChanged)
    Q_PROPERTY(int subtitleCount READ subtitleCount NOTIFY timelineChanged)
    Q_PROPERTY(int multiSelectedCount READ multiSelectedCount NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool hasMultiSelection READ hasMultiSelection NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool canDetachSelectedAudio READ canDetachSelectedAudio NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool canReattachSelectedAudio READ canReattachSelectedAudio NOTIFY selectionOrTimeChanged)

    Q_PROPERTY(bool canSplit READ canSplit NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool canFreeze READ canFreeze NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool canCopySelectedClip READ canCopySelectedClip NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(bool hasCopiedClip READ hasCopiedClip NOTIFY clipboardChanged)
    Q_PROPERTY(bool canPasteAttributes READ canPasteAttributes NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(QString splitHelp READ splitHelp NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(QString deleteHelp READ deleteHelp NOTIFY selectionOrTimeChanged)
    Q_PROPERTY(double snapGuideTime READ snapGuideTime NOTIFY snapChanged)
    Q_PROPERTY(int waveformRevision READ waveformRevision NOTIFY waveformChanged)
    Q_PROPERTY(int filmstripRevision READ filmstripRevision NOTIFY filmstripChanged)
    Q_PROPERTY(QVariantMap trackLocks READ trackLocks NOTIFY timelineChanged)
    Q_PROPERTY(bool voiceoverRecording READ voiceoverRecording NOTIFY voiceoverChanged)
    Q_PROPERTY(double voiceoverStartTime READ voiceoverStartTime NOTIFY voiceoverChanged)
    Q_PROPERTY(double voiceoverDuration READ voiceoverDuration NOTIFY voiceoverChanged)
    Q_PROPERTY(QVariantList voiceoverLivePeaks READ voiceoverLivePeaks NOTIFY voiceoverChanged)
    Q_PROPERTY(bool agentTimelineActive READ agentTimelineActive NOTIFY agentFeedbackChanged)
    Q_PROPERTY(double agentInspectionTime READ agentInspectionTime NOTIFY agentFeedbackChanged)
    Q_PROPERTY(QString agentActivityLabel READ agentActivityLabel NOTIFY agentFeedbackChanged)
    Q_PROPERTY(QVariantList agentInkRanges READ agentInkRanges NOTIFY agentFeedbackChanged)
    Q_PROPERTY(QVariantList preRenderRanges READ preRenderRanges NOTIFY preRenderChanged)
    Q_PROPERTY(bool preRenderingActive READ preRenderingActive NOTIFY preRenderChanged)

  public:
    using VoiceoverRecorderFactory = std::function<std::unique_ptr<VoiceoverRecorderBackend>()>;
    explicit EditorTimelineController(AppPreferences *preferences, QObject *parent = nullptr);
    ~EditorTimelineController() override;
    void setVoiceoverRecorderFactory(VoiceoverRecorderFactory factory) {
        m_voiceoverFactory = std::move(factory);
    }

    void setWaveformAnalyzer(EditorTimelineWaveformLoader::Analyze analyzer) {
        m_waveformAnalyzer = std::move(analyzer);
    }
    void bind(std::shared_ptr<const EditorSessionContext> context, EditorStore *store,
              EditorMediaSession *mediaSession, EditorPlaybackController *playback);
    void unbind();
    void refreshFromProject();
    void refreshFromMedia();
    void notifyPlaybackTimeChanged();
    bool isNotifyingPlaybackTime() const {
        return m_inPlaybackTimeNotify;
    }

    double duration() const;
    double fullSourceDuration() const;
    double zoom() const {
        return m_zoom;
    }
    bool snappingEnabled() const;
    void setSnappingEnabled(bool);
    bool hoverPreviewEnabled() const;
    void setHoverPreviewEnabled(bool);
    bool usesWaveformClips() const;
    void setUsesWaveformClips(bool);
    bool labelsCollapsed() const;
    void setLabelsCollapsed(bool);

    bool showsZoomTrack() const;
    bool showsScreenMotionTrack() const;
    bool showsCameraMotionTrack() const;
    bool showsOverlayTrack() const;
    bool showsAudioTrack() const;
    bool showsSubtitleTrack() const;
    bool showsCameraSyncTrack() const;
    int visibleOptionalTrackCount() const;
    bool hasAudioWaveforms() const;
    bool hasCameraTrack() const;

    QVariantList primarySegments() const;
    const QSet<QString> &selectedPrimaryIds() const {
        return m_selectedPrimaryIds;
    }
    QVariantList cutSeams() const;
    QVariantList zoomClips() const;
    QVariantList screenMotionClips() const;
    QVariantList cameraMotionClips() const;
    QVariantList overlayClips() const;
    QVariantList screenEffectClips() const;
    QVariantList keyboardHintClips() const;
    QVariantList audioClips() const;
    QVariantList subtitleClips() const;
    QVariantList cameraSyncAnchors() const;
    QString selectedCameraSyncAnchorId() const {
        return m_selectedCameraSyncAnchorId;
    }
    QVariantList recordingMarkers() const;
    QVariantList overviewMarkers() const;
    int zoomCount() const;
    int screenMotionCount() const;
    int cameraMotionCount() const;
    int overlayCount() const;
    int screenEffectCount() const;
    int keyboardHintCount() const;
    int audioClipCount() const;
    int subtitleCount() const;
    int multiSelectedCount() const;
    bool hasMultiSelection() const;
    bool canDetachSelectedAudio() const;
    bool canReattachSelectedAudio() const;

    bool canSplit() const;
    bool canFreeze() const;
    bool canDelete() const;
    bool canCopySelectedClip() const;
    bool hasCopiedClip() const;
    bool canPasteAttributes() const;
    QString splitHelp() const;
    QString deleteHelp() const;
    double snapGuideTime() const {
        return m_snap.targetTime().value_or(-1.0);
    }
    int waveformRevision() const {
        return m_waveformRevision;
    }
    int filmstripRevision() const {
        return m_filmstripRevision;
    }

    // Waveform sampling for TimelineWaveformItem & SpeechAnalysis.
    QVector<double> sampleMergedWaveform(double width, double outputStart,
                                         double outputDuration) const;
    QVector<float> mergedWaveformPeaks() const;

    // Live AI timeline inspection pointer & blue ink overlay.
    bool agentTimelineActive() const { return m_agentTimelineActive; }
    double agentInspectionTime() const { return m_agentInspectionTime; }
    QString agentActivityLabel() const { return m_agentActivityLabel; }
    QVariantList agentInkRanges() const { return m_agentInkRanges; }
    Q_INVOKABLE void showAgentTimelineFeedback(double inspectionTime,
                                               const QString &activityLabel,
                                               const QVariantList &inkRanges = {},
                                               int autoClearMs = 2800);
    Q_INVOKABLE void clearAgentTimelineFeedback();
    // Cached filmstrip frames for TimelineFilmstripItem + async trigger.
    QHash<qint64, QImage> filmstripFrames(double sourceStart, double sourceDuration) const;
    void requestFilmstripTiles(double sourceStart, double sourceDuration, QSizeF clipSize,
                               double visibleLower, double visibleUpper);
    QSizeF sourceDisplaySize() const;

    // QML-facing controls & editing commands.
    Q_INVOKABLE void setZoom(double value);
    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void zoomToFit();
    Q_INVOKABLE double wheelZoomTarget(double deltaY) const;
    Q_INVOKABLE void setTrackVisible(const QString &trackName, bool visible);
    Q_INVOKABLE void toggleTrack(const QString &trackName);

    Q_INVOKABLE void selectPrimarySegment(const QString &id, bool shiftHeld = false,
                                          bool ctrlHeld = false);
    static int computePrimaryReorderTargetIndex(const QVector<ResolvedSegment> &segments,
                                                const QString &segmentId,
                                                double translationSeconds);
    Q_INVOKABLE int previewPrimaryReorderIndex(const QString &segmentId,
                                               double translationSeconds) const;
    Q_INVOKABLE void selectZoom(const QString &id);
    Q_INVOKABLE void selectScreenMotion(const QString &id);
    Q_INVOKABLE void selectCameraMotion(const QString &id);
    Q_INVOKABLE void selectOverlay(const QString &kind, const QString &id);
    Q_INVOKABLE QString addAnimationAtPlayhead(const QString &templateKind = QStringLiteral("lowerThird"),
                                               const QString &title = QStringLiteral("重点标注"),
                                               const QString &subtitle = QString());
    Q_INVOKABLE QString addScreenEffectClipAtPlayhead();
    Q_INVOKABLE void removeScreenEffectClipById(const QString &id);
    Q_INVOKABLE void toggleKeyboardHintHidden(const QString &markerKey);
    Q_INVOKABLE void toggleKeyboardHintMuted(const QString &markerKey);
    Q_INVOKABLE void deleteKeyboardHint(const QString &markerKey);
    Q_INVOKABLE void selectAudioClip(const QString &id);
    Q_INVOKABLE void selectSubtitle(const QString &id);
    Q_INVOKABLE QString addSubtitleAtPlayhead(const QString &text = QString());
    Q_INVOKABLE void beginSubtitleDrag(const QString &id, const QString &mode);
    Q_INVOKABLE void updateSubtitleDrag(double deltaSeconds, double documentWidth, bool shiftHeld);
    Q_INVOKABLE void endSubtitleDrag(bool commit);
    Q_INVOKABLE void removeSubtitleById(const QString &id);
    Q_INVOKABLE int importSrtFile(const QString &filePath);
    Q_INVOKABLE int importSrtUrl(const QUrl &url);
    Q_INVOKABLE bool exportSrtFile(const QString &filePath) const;
    Q_INVOKABLE bool exportSrtUrl(const QUrl &url) const;
    Q_INVOKABLE void toggleClipMultiSelection(const QString &kind, const QString &id);
    Q_INVOKABLE void applyMarqueeSelection(const QVariantList &items, bool additive = false);
    Q_INVOKABLE void clearMultiSelection();
    Q_INVOKABLE void clearSelection();

    // Audio detach / re-attach & Audio track edits (Batch B).
    Q_INVOKABLE void detachAudioFromSegment(const QString &segmentId);
    Q_INVOKABLE void reattachAudioForId(const QString &segmentOrClipId);
    Q_INVOKABLE void detachSelectedAudio();
    Q_INVOKABLE void reattachSelectedAudio();
    Q_INVOKABLE void beginAudioClipDrag(const QString &id, const QString &mode);
    Q_INVOKABLE void updateAudioClipDrag(double deltaSeconds, double documentWidth, bool shiftHeld);
    Q_INVOKABLE void endAudioClipDrag(bool commit);
    Q_INVOKABLE void removeAudioClipById(const QString &id);
    Q_INVOKABLE void setAudioClipVolume(const QString &id, double volume);
    Q_INVOKABLE void setAudioClipMuted(const QString &id, bool muted);
    Q_INVOKABLE void setAudioClipFades(const QString &id, double fadeIn, double fadeOut);

    // Overlay video & layer order edits (Batch B).
    Q_INVOKABLE void setOverlayAboveCamera(const QString &kind, const QString &id,
                                           bool aboveCamera);
    Q_INVOKABLE void setVideoClipProperties(const QString &id, double playbackRate,
                                            double cornerRadius, double volume, double width,
                                            double opacity, bool aboveCamera);

    Q_INVOKABLE void splitAtPlayhead();
    Q_INVOKABLE void freezeAtPlayhead(double durationSeconds = 2.0);
    Q_INVOKABLE void freezePrimarySegmentAtPlayhead(const QString &segmentId,
                                                    double durationSeconds = 2.0);
    Q_INVOKABLE void freezeVideoOverlayAtPlayhead(const QString &clipId,
                                                  double durationSeconds = 2.0);
    Q_INVOKABLE void rippleTrimBeforePlayhead();
    Q_INVOKABLE void rippleTrimAfterPlayhead();
    Q_INVOKABLE bool deleteSelection();

    // Clip clipboard & attribute transfer (EditorEffectTransfer.swift).
    Q_INVOKABLE void copySelectedClip();
    Q_INVOKABLE bool pasteClipAtPlayhead();
    Q_INVOKABLE bool pasteClipAtTime(double outputTime, double documentWidth = 1000.0);
    Q_INVOKABLE bool pasteAttributesToSelection();

    // Primary lane edits.
    Q_INVOKABLE void splitPrimaryAt(double outputTime);
    Q_INVOKABLE void trimPrimaryEdge(const QString &segmentId, const QString &edge,
                                     double newOutputTime);
    Q_INVOKABLE void removePrimarySegmentById(const QString &segmentId);
    Q_INVOKABLE void reorderPrimarySegment(const QString &segmentId, int targetIndex);
    Q_INVOKABLE void setPrimarySegmentRate(const QString &segmentId, double rate);
    Q_INVOKABLE void mergeAdjacentSegments(const QString &previousId, const QString &nextId);
    Q_INVOKABLE void restoreCutGap(const QString &previousId, const QString &nextId);
    Q_INVOKABLE bool canJoinSeam(const QString &leftId, const QString &rightId) const;
    Q_INVOKABLE bool canRecoverSeamGap(const QString &leftId, const QString &rightId) const;
    Q_INVOKABLE bool joinSegmentsAtSeam(const QString &leftId, const QString &rightId);
    Q_INVOKABLE bool recoverSeamGap(const QString &leftId, const QString &rightId);

    // Track locks.
    QVariantMap trackLocks() const;
    Q_INVOKABLE bool isTrackLocked(const QString &trackName) const;
    Q_INVOKABLE void setTrackLocked(const QString &trackName, bool locked);
    Q_INVOKABLE void toggleTrackLock(const QString &trackName);

    // Voiceover recording.
    bool voiceoverRecording() const { return m_voiceoverRecording; }
    double voiceoverStartTime() const { return m_voiceoverStartTime; }
    double voiceoverDuration() const { return m_voiceoverDuration; }
    QVariantList voiceoverLivePeaks() const { return m_voiceoverLivePeaks; }
    Q_INVOKABLE bool startVoiceoverRecording();
    Q_INVOKABLE QString stopVoiceoverRecording();
    Q_INVOKABLE void cancelVoiceoverRecording();

    // Zoom lane edits.
    Q_INVOKABLE void createZoomRange(double startTime, double endTime);
    Q_INVOKABLE void beginZoomDrag(const QString &id, const QString &mode);
    Q_INVOKABLE void updateZoomDrag(double deltaSeconds, double documentWidth, bool shiftHeld);
    Q_INVOKABLE void endZoomDrag(bool commit);
    Q_INVOKABLE void removeZoomById(const QString &id);

    // Motion lane edits (track = "screen" | "camera").
    Q_INVOKABLE void createMotionRange(const QString &track, double startTime, double endTime);
    Q_INVOKABLE void beginMotionDrag(const QString &track, const QString &id, const QString &mode);
    Q_INVOKABLE void updateMotionDrag(double deltaSeconds, double documentWidth, bool shiftHeld);
    Q_INVOKABLE void endMotionDrag(bool commit);
    Q_INVOKABLE void removeMotionById(const QString &track, const QString &id);

    // Overlay lane edits (kind = "mosaic" | "sticker").
    Q_INVOKABLE void beginOverlayDrag(const QString &kind, const QString &id, const QString &mode);
    Q_INVOKABLE void updateOverlayDrag(double deltaSeconds, double documentWidth, bool shiftHeld);
    Q_INVOKABLE void endOverlayDrag(bool commit);
    Q_INVOKABLE void removeOverlayById(const QString &kind, const QString &id);

    // Recording markers (source-aware point & range markers).
    Q_INVOKABLE QString addSourceAwareMarkerAtPlayhead(const QString &label = QString());
    Q_INVOKABLE QString addMarkerAt(double outputTime, double duration = 0.0,
                                    const QString &label = QString(),
                                    const QString &kind = QString());
    Q_INVOKABLE bool renameMarker(const QString &id, const QString &label);
    Q_INVOKABLE bool updateMarkerRange(const QString &id, double outputStart,
                                       double outputDuration);
    Q_INVOKABLE bool setMarkerStatus(const QString &id, const QString &status);
    Q_INVOKABLE void seekRecordingMarker(const QString &id);
    Q_INVOKABLE void removeRecordingMarker(const QString &id);
    Q_INVOKABLE void deleteMarker(const QString &id) { removeRecordingMarker(id); }
    Q_INVOKABLE bool clearAllMarkers();

    // Selective attribute paste (Ctrl+Shift+V / Ctrl+Alt+V) & multi-selection accessor.
    Q_INVOKABLE QVariantList availablePasteAttributes() const;
    Q_INVOKABLE int pasteSelectedAttributesToSelection(const QStringList &attributeKeys);
    const QVector<EditorSelection> &multiSelection() const { return m_multiSelection; }
    QVector<double> snapTargetTimes(const QString &excludedId = QString()) const {
        return magneticTargets(excludedId);
    }

    // Camera sync anchor track (EditorTimelineCameraSync.swift).
    Q_INVOKABLE void selectCameraSyncAnchor(const QString &id);
    Q_INVOKABLE void addCameraSyncAnchorAtTime(double outputTime, double offsetSeconds = 0.0);
    Q_INVOKABLE void beginCameraSyncAnchorDrag(const QString &id);
    Q_INVOKABLE void updateCameraSyncAnchorDrag(double deltaY, double amplitudePixels = 14.0);
    Q_INVOKABLE void endCameraSyncAnchorDrag(bool commit);
    Q_INVOKABLE void removeCameraSyncAnchor(const QString &id);

    // Selective timeline clip / range green pre-render cache.
    QVariantList preRenderRanges() const;
    bool preRenderingActive() const;
    Q_INVOKABLE bool preRenderRange(double startTime, double endTime);
    Q_INVOKABLE int preRenderSelectedClips();
    Q_INVOKABLE bool preRenderMarkerRange(const QString &markerId);
    Q_INVOKABLE void clearPreRenderCache();

    Q_INVOKABLE void cancelActiveGesture();

  signals:
    void timelineChanged();
    void zoomChanged();
    void visibilityChanged();
    void preferencesChanged();
    void playbackTimeChanged();
    void selectionOrTimeChanged();
    void clipboardChanged();
    void snapChanged();
    void waveformChanged();
    void filmstripChanged();
    void voiceoverChanged();
    void agentFeedbackChanged();
    void preRenderChanged();
    void errorOccurred(const QString &message);

  private:
    std::optional<TimelineMap> currentTimelineMap() const;
    QVector<double> magneticTargets(const QString &excludedId) const;
    void reloadWaveforms();
    void revealSelectionIfNeeded(const EditorSelection &);
    void persistZoom();

    QPointer<AppPreferences> m_preferences;
    std::shared_ptr<const EditorSessionContext> m_context;
    QPointer<EditorStore> m_store;
    QPointer<EditorMediaSession> m_mediaSession;
    QPointer<EditorPlaybackController> m_playback;
    EditorTimelineWaveformLoader::Analyze m_waveformAnalyzer;

    double m_zoom = 1.0;
    qint64 m_trackVisibility = EditorTimelineTrackVisibility::zoomVisible;
    bool m_audioTrackVisible = false;
    bool m_subtitleTrackVisible = false;
    bool m_inPlaybackTimeNotify = false;
    bool m_hasCachedTimeEditability = false;
    bool m_cachedCanSplit = false;
    bool m_cachedCanFreeze = false;
    bool m_cachedCanDelete = false;
    QString m_cachedActiveSegmentId;
    QSet<QString> m_selectedPrimaryIds;
    QVector<EditorSelection> m_multiSelection;
    bool isMultiSelected(EditorSelection::Kind kind, const QString &id) const;
    EditorTimelineMagneticSnap m_snap;

    // Active drag origins.
    struct ZoomDragState {
        ZoomClip origin;
        TimelineEdgeMode mode = TimelineEdgeMode::move;
    };
    struct MotionDragState {
        bool isCamera = false;
        QString id;
        TransitionTiming origin;
        MotionTimelineBounds bounds;
        TimelineEdgeMode mode = TimelineEdgeMode::move;
    };
    struct OverlayDragState {
        QString kind; // "mosaic" | "sticker" | "video"
        QString id;
        OverlayTiming origin;
        TimelineEdgeMode mode = TimelineEdgeMode::move;
        QVector<std::pair<EditorSelection, OverlayTiming>> groupPeers;
    };
    struct AudioDragState {
        QString id;
        OverlayTiming origin;
        double originSourceStart = 0.0;
        double playbackRate = 1.0;
        TimelineEdgeMode mode = TimelineEdgeMode::move;
        QVector<std::pair<EditorSelection, OverlayTiming>> groupPeers;
    };
    struct SubtitleDragState {
        QString id;
        OverlayTiming origin;
        TimelineEdgeMode mode = TimelineEdgeMode::move;
        QVector<std::pair<EditorSelection, OverlayTiming>> groupPeers;
    };
    struct CameraSyncDragState {
        QString id;
        double originOffset = 0.0;
        double displayRange = 0.25;
    };
    std::optional<ZoomDragState> m_zoomDrag;
    std::optional<MotionDragState> m_motionDrag;
    std::optional<OverlayDragState> m_overlayDrag;
    std::optional<AudioDragState> m_audioDrag;
    std::optional<SubtitleDragState> m_subtitleDrag;
    std::optional<CameraSyncDragState> m_cameraSyncDrag;
    QString m_selectedCameraSyncAnchorId;

    // Waveform cache & load generation.
    std::optional<EditorTimelineWaveformData> m_systemWaveform;
    std::optional<EditorTimelineWaveformData> m_micWaveform;
    mutable WaveformEnvelopeCache m_envelopeCache;
    quint64 m_waveformGen = 0;
    int m_waveformRevision = 0;

    // In-flight filmstrip decode deduplication.
    QSet<qint64> m_inflightFilmstripTimes;
    QSet<qint64> m_failedFilmstripTimes;
    int m_filmstripRevision = 0;

    // Voiceover live recording state.
    VoiceoverRecorderFactory m_voiceoverFactory;
    std::unique_ptr<VoiceoverRecorderBackend> m_voiceoverRecorder;
    QTimer *m_voiceoverTimer = nullptr;
    bool m_voiceoverRecording = false;
    bool m_voiceoverStartedPlayback = false;
    double m_voiceoverStartTime = 0.0;
    double m_voiceoverDuration = 0.0;
    qint64 m_voiceoverStartedMs = 0;
    QString m_voiceoverRelPath;
    QString m_voiceoverAbsPath;
    QVariantList m_voiceoverLivePeaks;

    // Live AI timeline inspection pointer & ink overlay.
    QTimer *m_agentFeedbackTimer = nullptr;
    bool m_agentTimelineActive = false;
    double m_agentInspectionTime = -1.0;
    QString m_agentActivityLabel;
    QVariantList m_agentInkRanges;

    // Selective timeline pre-render cache (green ruler indicator bar).
    TimelinePreviewCache m_previewCache;
};

} // namespace dogsc
