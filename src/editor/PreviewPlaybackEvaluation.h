// DogSCApp/PreviewAnimationPreparation.swift, EditorCanvasPreviewCaches.swift
// and the evaluation half of EditorCanvasPreviewSupport.swift: what the
// preview's display loop evaluates per tick, without any pixels.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/CameraMotion.h"
#include "core/FrameScene.h"
#include "core/MediaTimeline.h"
#include "core/RecorderProject.h"
#include "core/ScreenMotion.h"
#include "core/StickerTransition.h"
#include "core/Zoom.h"
#include "AppPreferences.h"
#include <QFuture>
#include <QHash>
#include <QObject>
#include <atomic>
#include <map>
#include <memory>
namespace dogsc {
// One animation sampling contract for the native display loop and its CPU
// plan cache. The paused/export evaluators are deliberately not quantized.
namespace PreviewAnimationCadence {
inline constexpr int framesPerSecond = 60;
double sampleTime(double time);
} // namespace PreviewAnimationCadence

struct EditorCanvasPlaybackTracks {
    ZoomTrack zoom;
    ScreenMotionTrack screenMotion;
    CameraMotionTrack cameraMotion;
    StickerTransitionTrack stickers;
    SortedIntervalTrack<MosaicClip> mosaics;
    SortedIntervalTrack<VideoClip> videoOverlays;
    SortedIntervalTrack<AnimationClip> animations;
    SortedIntervalTrack<SubtitleCue> subtitles;
};

// Keeps the indexed playback tracks coherent with one exact project snapshot;
// each track is rebuilt only when its own clips change.
class EditorCanvasPlaybackTrackCache {
  public:
    explicit EditorCanvasPlaybackTrackCache(const RecorderProject &project);
    std::shared_ptr<const EditorCanvasPlaybackTracks> tracks(const RecorderProject &project,
                                                             double outputDuration);

  private:
    QVector<ZoomClip> m_zoomClips;
    QVector<ScreenMotionClip> m_screenClips;
    QVector<CameraMotionClip> m_cameraClips;
    QVector<StickerClip> m_stickerClips;
    QVector<MosaicClip> m_mosaicClips;
    QVector<VideoClip> m_videoClips;
    QVector<AnimationClip> m_animationClips;
    QVector<SubtitleCue> m_subtitleCues;
    std::optional<double> m_outputDuration;
    std::shared_ptr<const EditorCanvasPlaybackTracks> m_tracks;
};

// One display-link evaluation produced without publishing UI state.
struct SharedPreviewPlaybackFrame {
    FrameRenderPlan renderPlan;
    FrameScene semanticScene;
};

// Immutable inputs captured once per editor update. The 60 Hz playback loop
// evaluates only this context instead of rebuilding interaction geometry.
struct CanvasPlaybackEvaluationContext {
    RecorderProject project;
    quint64 projectRevision = 0;
    double outputDuration = 0;
    int frameRate = 60;
    QSizeF rasterCanvasSize{1920, 1080};
    double sourceAspectRatio = 16.0 / 9;
    std::optional<QSizeF> cameraSourceSize;
    std::optional<TimelineMediaPlan> cameraPlan;
    // Owned by the prepared media payload; compared by identity.
    std::shared_ptr<const ProjectPointerTrack> pointerTrack;
    std::optional<CursorAssetMetrics> cursorMetrics;
    QHash<QString, CursorAssetMetrics> cursorMetricsByAssetId;
    // Derived from `project` and `outputDuration`, so not part of equality.
    std::shared_ptr<const EditorCanvasPlaybackTracks> tracks;

    bool operator==(const CanvasPlaybackEvaluationContext &) const;
    SharedPreviewPlaybackFrame refreshingCursor(const SharedPreviewPlaybackFrame &cached,
                                                double presentationTime) const;
    // Cached and uncached animation plans share the 60 Hz grid; the pointer
    // and media clock keep the exact display timestamp.
    SharedPreviewPlaybackFrame playbackFrame(double presentationTime) const;
    SharedPreviewPlaybackFrame frame(double presentationTime) const;
};

namespace PreviewAnimationPreparation {
struct Interval {
    double start = 0, end = 0, entryDuration = 0;
    bool isOpening = false;
};
QVector<Interval> intervals(const CanvasPlaybackEvaluationContext &);
// The nearest real combined graphs, opening phases included (at most four).
QVector<double> prewarmTimes(double around, const CanvasPlaybackEvaluationContext &);
} // namespace PreviewAnimationPreparation

// A few semantic plans, never decoded frames or full-size pixels.
class EditorCanvasEffectPrewarmPlanCache {
  public:
    QVector<FrameRenderPlan> plans(double around, const CanvasPlaybackEvaluationContext &);

  private:
    std::optional<CanvasPlaybackEvaluationContext> m_evaluation;
    QVector<double> m_times;
    QVector<FrameRenderPlan> m_plans;
};

// Crop handles mutate only the draft rectangle: one normalized source frame
// survives draft changes.
class EditorCanvasCropSourceFrameCache {
  public:
    SharedPreviewPlaybackFrame frame(const RecorderProject &normalizedProject, QSizeF size,
                                     double sourceAspect,
                                     const std::function<SharedPreviewPlaybackFrame()> &build);

  private:
    std::optional<RecorderProject> m_project;
    QSizeF m_size;
    double m_aspect = 0;
    std::optional<SharedPreviewPlaybackFrame> m_frame;
};

// A bounded, cancellable cache of the exact scene plans needed by the next
// authored animation interval. It caches no media and no pixels; it only
// moves the burst of project/track/motion evaluation out of the display loop.
class EditorCanvasPlaybackPlanCache : public QObject {
    Q_OBJECT
  public:
    struct Handle {
        quint64 generation = 0;
        int frameRate = PreviewAnimationCadence::framesPerSecond;
        bool operator==(const Handle &) const = default;
    };
    explicit EditorCanvasPlaybackPlanCache(int idleMilliseconds = 180, QObject *parent = nullptr);
    ~EditorCanvasPlaybackPlanCache() override;
    // Prepares only while stationary; playing or interacting stops the
    // background work but keeps entries already completed.
    std::optional<Handle> prepare(double outputTime, const CanvasPlaybackEvaluationContext &,
                                  bool isPlaying, bool isInteracting);
    std::optional<SharedPreviewPlaybackFrame> frame(double outputTime, const Handle &) const;
    void invalidate();
    bool isPreparing() const {
        return m_task.isRunning();
    }
    qsizetype cachedFrameCount() const {
        return qsizetype(m_frames.size());
    }
    static std::optional<std::pair<int, int>>
    animationFrameRange(double around, const CanvasPlaybackEvaluationContext &);

  private:
    struct Input {
        CanvasPlaybackEvaluationContext evaluation;
        std::pair<int, int> range;
        bool operator==(const Input &) const = default;
    };
    int m_idleMilliseconds;
    std::optional<Input> m_input;
    std::map<int, SharedPreviewPlaybackFrame> m_frames;
    QFuture<void> m_task;
    std::shared_ptr<std::atomic_bool> m_cancel;
    quint64 m_generation = 0;
    void cancelTask();
    void startPreparation(const Input &);
    void install(const QVector<std::pair<int, SharedPreviewPlaybackFrame>> &, quint64 generation);
};

// EditorPreviewResolutionMode.label / .detail.
QString editorPreviewResolutionLabel(EditorPreviewResolutionMode);
QString editorPreviewResolutionDetail(EditorPreviewResolutionMode);
namespace CanvasPreviewInteractionPolicy {
// Playback shows only composited project pixels.
inline bool showsEditingOverlays(bool isPlaying) {
    return !isPlaying;
}
} // namespace CanvasPreviewInteractionPolicy
} // namespace dogsc
