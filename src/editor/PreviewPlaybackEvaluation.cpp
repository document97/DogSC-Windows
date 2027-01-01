#include "PreviewPlaybackEvaluation.h"
#include <QPointer>
#include <QThread>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <set>
namespace dogsc {
namespace PreviewAnimationCadence {
double sampleTime(double time) {
    const double safe = std::isfinite(time) ? std::max(time, 0.0) : 0;
    return std::round(safe * framesPerSecond) / framesPerSecond;
}
} // namespace PreviewAnimationCadence

EditorCanvasPlaybackTrackCache::EditorCanvasPlaybackTrackCache(const RecorderProject &project)
    : m_zoomClips(project.timeline.zoomClips), m_screenClips(project.timeline.screenMotionClips),
      m_cameraClips(project.timeline.cameraMotionClips),
      m_stickerClips(project.timeline.stickerClips),
      m_mosaicClips(project.timeline.mosaicClips),
      m_videoClips(project.timeline.videoClips),
      m_animationClips(project.timeline.animationClips),
      m_subtitleCues(project.timeline.subtitleCues),
      m_tracks(std::make_shared<EditorCanvasPlaybackTracks>(EditorCanvasPlaybackTracks{
          ZoomTrack(m_zoomClips), ScreenMotionTrack(m_screenClips),
          CameraMotionTrack(m_cameraClips), StickerTransitionTrack(m_stickerClips),
          SortedIntervalTrack<MosaicClip>(m_mosaicClips),
          SortedIntervalTrack<VideoClip>(m_videoClips),
          SortedIntervalTrack<AnimationClip>(m_animationClips),
          SortedIntervalTrack<SubtitleCue>(m_subtitleCues)})) {}

std::shared_ptr<const EditorCanvasPlaybackTracks>
EditorCanvasPlaybackTrackCache::tracks(const RecorderProject &project, double outputDuration) {
    const auto &timeline = project.timeline;
    const bool zoomChanged = m_zoomClips != timeline.zoomClips || m_outputDuration != outputDuration,
               screenChanged = m_screenClips != timeline.screenMotionClips,
               cameraChanged = m_cameraClips != timeline.cameraMotionClips,
               stickersChanged = m_stickerClips != timeline.stickerClips,
               mosaicsChanged = m_mosaicClips != timeline.mosaicClips,
               videosChanged = m_videoClips != timeline.videoClips,
               animationsChanged = m_animationClips != timeline.animationClips,
               subtitlesChanged = m_subtitleCues != timeline.subtitleCues;
    if (!zoomChanged && !screenChanged && !cameraChanged && !stickersChanged &&
        !mosaicsChanged && !videosChanged && !animationsChanged && !subtitlesChanged)
        return m_tracks;
    auto next = std::make_shared<EditorCanvasPlaybackTracks>(*m_tracks);
    if (zoomChanged) {
        m_outputDuration = outputDuration;
        m_zoomClips = timeline.zoomClips;
        next->zoom = ZoomTrack(m_zoomClips, outputDuration);
    }
    if (screenChanged) {
        m_screenClips = timeline.screenMotionClips;
        next->screenMotion = ScreenMotionTrack(m_screenClips);
    }
    if (cameraChanged) {
        m_cameraClips = timeline.cameraMotionClips;
        next->cameraMotion = CameraMotionTrack(m_cameraClips);
    }
    if (stickersChanged) {
        m_stickerClips = timeline.stickerClips;
        next->stickers = StickerTransitionTrack(m_stickerClips);
    }
    if (mosaicsChanged) {
        m_mosaicClips = timeline.mosaicClips;
        next->mosaics = SortedIntervalTrack<MosaicClip>(m_mosaicClips);
    }
    if (videosChanged) {
        m_videoClips = timeline.videoClips;
        next->videoOverlays = SortedIntervalTrack<VideoClip>(m_videoClips);
    }
    if (animationsChanged) {
        m_animationClips = timeline.animationClips;
        next->animations = SortedIntervalTrack<AnimationClip>(m_animationClips);
    }
    if (subtitlesChanged) {
        m_subtitleCues = timeline.subtitleCues;
        next->subtitles = SortedIntervalTrack<SubtitleCue>(m_subtitleCues);
    }
    m_tracks = std::move(next);
    return m_tracks;
}

bool CanvasPlaybackEvaluationContext::operator==(const CanvasPlaybackEvaluationContext &other) const {
    const bool sameProject = (projectRevision != 0 && projectRevision == other.projectRevision)
                                 ? true
                                 : (project == other.project);
    return outputDuration == other.outputDuration && frameRate == other.frameRate &&
           rasterCanvasSize == other.rasterCanvasSize &&
           sourceAspectRatio == other.sourceAspectRatio &&
           cameraSourceSize == other.cameraSourceSize && pointerTrack == other.pointerTrack &&
           cursorMetrics == other.cursorMetrics &&
           cursorMetricsByAssetId == other.cursorMetricsByAssetId &&
           cameraPlan == other.cameraPlan && sameProject;
}

SharedPreviewPlaybackFrame
CanvasPlaybackEvaluationContext::refreshingCursor(const SharedPreviewPlaybackFrame &cached,
                                                  double presentationTime) const {
    auto plan = refreshingFrameCursor(cached.renderPlan, presentationTime, project,
                                      pointerTrack.get(), cursorMetrics, cursorMetricsByAssetId,
                                      tracks->zoom);
    return {plan, plan.scene};
}

SharedPreviewPlaybackFrame CanvasPlaybackEvaluationContext::playbackFrame(double time) const {
    return refreshingCursor(frame(PreviewAnimationCadence::sampleTime(time)), time);
}

SharedPreviewPlaybackFrame CanvasPlaybackEvaluationContext::frame(double time) const {
    FrameSceneRequest request;
    request.time = time;
    request.canvasSize = rasterCanvasSize;
    request.sourceAspectRatio = sourceAspectRatio;
    request.cameraSourceSize = cameraSourceSize;
    request.pointerTrack = pointerTrack.get();
    request.cursorMetrics = cursorMetrics;
    request.cursorMetricsByAssetId = cursorMetricsByAssetId;
    request.zoomTrack = &tracks->zoom;
    request.screenMotionTrack = &tracks->screenMotion;
    request.cameraMotionTrack = &tracks->cameraMotion;
    request.stickerTrack = &tracks->stickers;
    request.mosaicTrack = &tracks->mosaics;
    request.videoOverlayTrack = &tracks->videoOverlays;
    request.animationTrack = &tracks->animations;
    request.subtitleTrack = &tracks->subtitles;
    auto plan = evaluateFrameRenderPlan(project, request, outputDuration, frameRate,
                                        cameraPlan ? &*cameraPlan : nullptr);
    // Reuse the evaluated presentation scene instead of evaluating twice.
    return {plan, plan.scene};
}

namespace PreviewAnimationPreparation {
QVector<Interval> intervals(const CanvasPlaybackEvaluationContext &evaluation) {
    QVector<Interval> result;
    const auto &opening = evaluation.project.openingSequence;
    if (opening.isEnabled)
        result.push_back({0, opening.duration, opening.duration, true});
    for (const auto &clip : evaluation.tracks->zoom.animations())
        result.push_back({clip.startTime, clip.effectEndTime(),
                          std::min(clip.effectEndTime() - clip.startTime, .6)});
    for (const auto &clip : evaluation.tracks->screenMotion.clips())
        result.push_back({clip.timing.startTime, clip.timing.effectEndTime(),
                          clip.timing.leadInDuration});
    for (const auto &clip : evaluation.tracks->cameraMotion.clips())
        result.push_back({clip.timing.startTime, clip.timing.effectEndTime(),
                          clip.timing.leadInDuration});
    for (const auto &clip : evaluation.project.timeline.mosaicClips)
        result.push_back({clip.timing.startTime, clip.timing.endTime(), clip.transitionInDuration});
    for (const auto &clip : evaluation.project.timeline.stickerClips)
        result.push_back({clip.timing.startTime, clip.timing.endTime(), clip.enterDuration});
    return result;
}

QVector<double> prewarmTimes(double time, const CanvasPlaybackEvaluationContext &evaluation) {
    const double duration = evaluation.outputDuration;
    const double now = std::min(std::max(std::isfinite(time) ? time : 0, 0.0), duration);
    const double horizon = std::min(now + 8, duration);
    auto candidates = intervals(evaluation);
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                    [&](const Interval &interval) {
                                        return !(interval.end > now && interval.start <= horizon);
                                    }),
                     candidates.end());
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto &left, const auto &right) { return left.start < right.start; });
    std::set<double> times;
    for (const auto &interval : candidates) {
        const double end = std::min(interval.end, duration);
        const double remainingStart = std::max(now, interval.start);
        if (!(end > remainingStart))
            continue;
        const double offset = std::max(
            std::min(interval.entryDuration * .5, (end - interval.start) * .5), 1.0 / 60);
        times.insert(std::min(std::max(now, interval.start + offset), end - .001));
        if (interval.isOpening)
            times.insert(std::min(std::max(now, interval.start + (end - interval.start) * .82),
                                  end - .001));
    }
    QVector<double> result;
    for (const double value : times)
        if (value >= 0 && value <= horizon && result.size() < 4)
            result.push_back(value);
    return result;
}
} // namespace PreviewAnimationPreparation

QVector<FrameRenderPlan>
EditorCanvasEffectPrewarmPlanCache::plans(double around,
                                          const CanvasPlaybackEvaluationContext &evaluation) {
    const auto times = PreviewAnimationPreparation::prewarmTimes(around, evaluation);
    if (m_evaluation && *m_evaluation == evaluation && m_times == times)
        return m_plans;
    m_plans.clear();
    for (const double time : times)
        m_plans.push_back(evaluation.frame(time).renderPlan);
    m_evaluation = evaluation;
    m_times = times;
    return m_plans;
}

SharedPreviewPlaybackFrame EditorCanvasCropSourceFrameCache::frame(
    const RecorderProject &normalizedProject, QSizeF size, double sourceAspect,
    const std::function<SharedPreviewPlaybackFrame()> &build) {
    if (m_frame && m_project && *m_project == normalizedProject && m_size == size &&
        m_aspect == sourceAspect)
        return *m_frame;
    m_frame = build();
    m_project = normalizedProject;
    m_size = size;
    m_aspect = sourceAspect;
    return *m_frame;
}

EditorCanvasPlaybackPlanCache::EditorCanvasPlaybackPlanCache(int idleMilliseconds, QObject *parent)
    : QObject(parent), m_idleMilliseconds(idleMilliseconds) {}

EditorCanvasPlaybackPlanCache::~EditorCanvasPlaybackPlanCache() {
    cancelTask();
}

void EditorCanvasPlaybackPlanCache::cancelTask() {
    if (m_cancel)
        m_cancel->store(true);
    // Evaluation is cancelled between frames, so this wait is one frame long.
    m_task.waitForFinished();
    m_task = {};
    m_cancel.reset();
}

std::optional<EditorCanvasPlaybackPlanCache::Handle>
EditorCanvasPlaybackPlanCache::prepare(double outputTime,
                                       const CanvasPlaybackEvaluationContext &evaluation,
                                       bool isPlaying, bool isInteracting) {
    const auto nextRange = animationFrameRange(outputTime, evaluation);
    if (!m_input || !(m_input->evaluation == evaluation))
        invalidate();
    if (isPlaying || isInteracting)
        cancelTask();
    if (!nextRange)
        return std::nullopt;
    const Input nextInput{evaluation, *nextRange};
    if (isPlaying || isInteracting) {
        // Advancing the playhead changes the prospective range, not the
        // validity of prepared entries; out-of-range reads simply miss.
        if (!m_input || !(m_input->evaluation == evaluation) || m_frames.empty())
            return std::nullopt;
        return Handle{m_generation, PreviewAnimationCadence::framesPerSecond};
    }
    const qsizetype expected = nextRange->second - nextRange->first + 1;
    if (!m_input || !(*m_input == nextInput) ||
        (!m_task.isRunning() && qsizetype(m_frames.size()) < expected))
        startPreparation(nextInput);
    return Handle{m_generation, PreviewAnimationCadence::framesPerSecond};
}

std::optional<SharedPreviewPlaybackFrame>
EditorCanvasPlaybackPlanCache::frame(double outputTime, const Handle &handle) const {
    if (handle.generation != m_generation || !std::isfinite(outputTime))
        return std::nullopt;
    const int index = int(std::round(std::max(outputTime, 0.0) * std::max(handle.frameRate, 1)));
    const auto found = m_frames.find(index);
    if (found == m_frames.end())
        return std::nullopt;
    return found->second;
}

void EditorCanvasPlaybackPlanCache::invalidate() {
    ++m_generation;
    cancelTask();
    m_input.reset();
    m_frames.clear();
}

void EditorCanvasPlaybackPlanCache::startPreparation(const Input &nextInput) {
    const quint64 generation = ++m_generation;
    cancelTask();
    if (!m_input || !(*m_input == nextInput))
        m_frames.clear();
    m_input = nextInput;
    std::set<int> completed;
    for (const auto &entry : m_frames)
        completed.insert(entry.first);
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    const int idle = m_idleMilliseconds;
    QPointer<EditorCanvasPlaybackPlanCache> self(this);
    m_task = QtConcurrent::run([self, cancel, nextInput, completed, generation, idle] {
        // A short idle gate lets the user finish a gesture or press Play;
        // either cancels this task before it consumes CPU.
        for (int waited = 0; waited < idle; waited += 10) {
            if (cancel->load())
                return;
            QThread::msleep(10);
        }
        const int frameRate = PreviewAnimationCadence::framesPerSecond;
        QVector<std::pair<int, SharedPreviewPlaybackFrame>> batch;
        const auto flush = [&] {
            if (batch.isEmpty() || cancel->load())
                return;
            // The owner waits for this task before it is destroyed, so the
            // queued call cannot outlive it.
            QMetaObject::invokeMethod(
                self.data(),
                [self, batch, generation] {
                    if (self)
                        self->install(batch, generation);
                },
                Qt::QueuedConnection);
            batch.clear();
        };
        for (int index = nextInput.range.first; index <= nextInput.range.second; ++index) {
            if (cancel->load())
                return;
            if (completed.count(index))
                continue;
            batch.push_back({index, nextInput.evaluation.frame(double(index) / frameRate)});
            if (batch.size() == 8)
                flush();
        }
        flush();
    });
}

void EditorCanvasPlaybackPlanCache::install(
    const QVector<std::pair<int, SharedPreviewPlaybackFrame>> &batch, quint64 generation) {
    if (generation != m_generation || !m_input)
        return;
    for (const auto &[index, frame] : batch)
        m_frames.insert_or_assign(index, frame);
}

std::optional<std::pair<int, int>>
EditorCanvasPlaybackPlanCache::animationFrameRange(double requestedTime,
                                                   const CanvasPlaybackEvaluationContext &evaluation) {
    const double duration = std::max(evaluation.outputDuration, 0.0);
    if (!(duration > 0))
        return std::nullopt;
    const double now =
        std::min(std::max(std::isfinite(requestedTime) ? requestedTime : 0, 0.0), duration);
    const double horizonEnd = std::min(now + 8, duration);
    std::optional<PreviewAnimationPreparation::Interval> nearest;
    for (const auto &interval : PreviewAnimationPreparation::intervals(evaluation)) {
        if (!(interval.end > now && interval.start <= horizonEnd))
            continue;
        if (!nearest || interval.start < nearest->start ||
            (interval.start == nearest->start && interval.end < nearest->end))
            nearest = interval;
    }
    if (!nearest)
        return std::nullopt;
    const double frameDuration = 1.0 / PreviewAnimationCadence::framesPerSecond;
    const double start = std::max(now, nearest->start - .20);
    // Most authored enters/returns complete within a second; a 2.5-second cap
    // covers the transition and nearby overlap without copying the timeline.
    const double end = std::min(duration, std::min(std::max(nearest->end + .20, start + .50),
                                                   start + 2.50));
    const int first = std::max(int(std::floor(start / frameDuration)), 0);
    const int last = std::max(int(std::ceil(end / frameDuration)), first);
    return std::pair{first, last};
}

QString editorPreviewResolutionLabel(EditorPreviewResolutionMode mode) {
    return mode == EditorPreviewResolutionMode::low ? QStringLiteral("清晰预览")
                                                    : QStringLiteral("完整分辨率");
}

QString editorPreviewResolutionDetail(EditorPreviewResolutionMode mode) {
    return mode == EditorPreviewResolutionMode::low ? QStringLiteral("播放更流畅")
                                                    : QStringLiteral("保留素材细节");
}
} // namespace dogsc
