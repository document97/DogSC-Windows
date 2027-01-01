#include "EditorTimelineController.h"
#include "EditorClipClipboard.h"
#include "EditorPresentation.h"
#include "core/ProjectEditing.h"
#include "core/ScreenMotion.h"
#include "core/SubtitleSrt.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/WindowsMicrophoneRecorder.h"
#include "storage/ProjectMediaExchange.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStringDecoder>
#include <QFutureWatcher>
#include <QThread>
#include <QUuid>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
constexpr double kMinimumPrimaryDuration = 0.25;
constexpr double kMinimumEffectDuration = 0.08;

double nextFinerRulerStep(double step) {
    if (!std::isfinite(step) || step <= 0.0)
        return 0.5;
    const double mag = std::pow(10.0, std::floor(std::log10(step)));
    const double norm = step / mag;
    if (norm <= 1.05) return 0.5 * mag;
    if (norm <= 2.1) return 1.0 * mag;
    if (norm <= 5.1) return 2.0 * mag;
    return 5.0 * mag;
}

bool zoomPrecedes(const ZoomClip &a, const ZoomClip &b) {
    return a.startTime == b.startTime ? a.id < b.id : a.startTime < b.startTime;
}

TimelineEdgeMode edgeModeFromString(const QString &mode) {
    if (mode == QLatin1String("leading")) return TimelineEdgeMode::leading;
    if (mode == QLatin1String("trailing")) return TimelineEdgeMode::trailing;
    return TimelineEdgeMode::move;
}

QString compactNumber(double v, int digits = 1) {
    QString s = QString::number(v, 'f', digits);
    while (s.contains(QLatin1Char('.')) && (s.endsWith(QLatin1Char('0')) || s.endsWith(QLatin1Char('.')))) {
        const bool dot = s.endsWith(QLatin1Char('.'));
        s.chop(1);
        if (dot) break;
    }
    return s;
}

template <class Clip>
MotionTimelineBounds motionBoundsFor(const QString &id, const QVector<Clip> &clips,
                                     double timelineDuration) {
    QVector<int> order(clips.size());
    for (int i = 0; i < clips.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const double sa = clips[a].timing.startTime, sb = clips[b].timing.startTime;
        return sa == sb ? clips[a].id < clips[b].id : sa < sb;
    });
    int pos = -1;
    for (int i = 0; i < order.size(); ++i)
        if (clips[order[i]].id == id) {
            pos = i;
            break;
        }
    MotionTimelineBounds bounds;
    bounds.nextStart = std::max(timelineDuration, 0.0);
    if (pos < 0)
        return bounds;
    if (pos > 0) {
        const auto &prev = clips[order[pos - 1]].timing;
        bounds.previousEnd = std::max(prev.endTime(), 0.0);
        bounds.previousClear = std::max(prev.effectEndTime(), 0.0);
    }
    if (pos + 1 < order.size())
        bounds.nextStart = std::max(clips[order[pos + 1]].timing.startTime, 0.0);
    return bounds;
}
} // namespace

// MARK: - Ruler

double EditorTimelineRuler::majorStep(double duration, double width, double targetSpacing) {
    if (!std::isfinite(duration) || duration <= 0.0 || !std::isfinite(width) || width <= 0.0)
        return 1.0;
    const double rawStep = duration / std::max(width / std::max(targetSpacing, 1.0), 1.0);
    const double magnitude = std::pow(10.0, std::floor(std::log10(std::max(rawStep, 0.0001))));
    const double normalized = rawStep / magnitude;
    double nice = 10.0;
    if (normalized <= 1.0) nice = 1.0;
    else if (normalized <= 2.0) nice = 2.0;
    else if (normalized <= 5.0) nice = 5.0;
    return nice * magnitude;
}

QVector<TimelineRulerScaleLayer> EditorTimelineRuler::scaleLayers(double duration, double width,
                                                                  double targetSpacing) {
    if (!std::isfinite(duration) || duration <= 0.0 || !std::isfinite(width) || width <= 0.0)
        return {};
    const double rawStep = duration / std::max(width / std::max(targetSpacing, 1.0), 1.0);
    const double coarse = majorStep(duration, width, targetSpacing);
    const double fine = nextFinerRulerStep(coarse);
    const double denom = std::log(coarse / fine);
    const double rawProgress = denom > 0.0 ? std::log(coarse / std::max(rawStep, fine)) / denom : 0.0;
    const double progress = std::clamp(rawProgress, 0.0, 1.0);
    if (progress <= 0.001)
        return {{coarse, 1.0}};
    if (progress >= 0.999)
        return {{fine, 1.0}};
    return {{coarse, 1.0 - progress}, {fine, progress}};
}

QVector<TimelineRulerTick> EditorTimelineRuler::visibleTicks(double major, double duration,
                                                             double width, double visibleStart,
                                                             double visibleEnd, double guardBand) {
    if (!std::isfinite(major) || major <= 0.0 || !std::isfinite(duration) || duration <= 0.0 ||
        !std::isfinite(width) || width <= 0.0)
        return {};
    const double lower = std::max(visibleStart - std::max(guardBand, 0.0), 0.0);
    const double upper = std::min(visibleEnd + std::max(guardBand, 0.0), width);
    const double lowerTime = duration * (lower / width);
    const double upperTime = duration * (upper / width);
    const double minor = major / 2.0;
    const int firstIndex = std::max(int(std::floor(lowerTime / minor)) - 1, 0);
    const int finalIndex =
        std::min(int(std::ceil(upperTime / minor)) + 1, int(std::floor(duration / minor)));
    if (finalIndex < firstIndex)
        return {};
    QVector<TimelineRulerTick> out;
    out.reserve(finalIndex - firstIndex + 1);
    for (int i = firstIndex; i <= finalIndex; ++i)
        out.push_back({std::min(double(i) * minor, duration), (i % 2) == 0});
    return out;
}

// MARK: - Magnetic Snap

void EditorTimelineMagneticSnap::reset() {
    m_candidates.reset();
    m_suppressed.clear();
    release();
}

void EditorTimelineMagneticSnap::release() {
    m_targetTime.reset();
    m_heldOffset = 0.0;
}

double EditorTimelineMagneticSnap::resolve(double proposed, const QVector<double> &offsets,
                                           const QVector<double> &initial, double pointsPerSecond,
                                           bool shiftBypass,
                                           const std::function<QVector<double>()> &targets) {
    if (!std::isfinite(proposed) || pointsPerSecond <= 0.0)
        return proposed;
    const double capture = 7.0 / pointsPerSecond;
    const double escape = 14.0 / pointsPerSecond;
    if (!m_candidates) {
        QVector<double> pts;
        for (double t : targets())
            if (std::isfinite(t))
                pts.push_back(t);
        std::sort(pts.begin(), pts.end());
        pts.erase(std::unique(pts.begin(), pts.end(),
                              [](double a, double b) { return std::abs(a - b) < 1e-9; }),
                  pts.end());
        m_suppressed.clear();
        for (double p : pts)
            for (double init : initial)
                if (std::abs(init - p) < 0.00001) {
                    m_suppressed.push_back(p);
                    break;
                }
        m_candidates = std::move(pts);
    }
    m_suppressed.removeIf([&](double p) {
        for (double o : offsets)
            if (std::abs(proposed + o - p) <= escape)
                return false;
        return true;
    });
    if (shiftBypass) {
        release();
        return proposed;
    }
    if (m_targetTime && std::abs(proposed + m_heldOffset - *m_targetTime) <= escape)
        return *m_targetTime - m_heldOffset;
    release();
    const auto &points = *m_candidates;
    double bestDist = std::numeric_limits<double>::infinity();
    std::optional<double> bestTime;
    double bestOffset = 0.0;
    for (double offset : offsets) {
        const double pos = proposed + offset;
        const auto it = std::lower_bound(points.cbegin(), points.cend(), pos);
        const int idx = int(std::distance(points.cbegin(), it));
        for (int probe : {idx - 1, idx}) {
            if (probe < 0 || probe >= points.size())
                continue;
            const double p = points[probe];
            const bool isSuppressed = std::any_of(m_suppressed.cbegin(), m_suppressed.cend(),
                                                  [&](double s) { return std::abs(s - p) < 1e-9; });
            if (isSuppressed)
                continue;
            const double d = std::abs(p - pos);
            if (d <= capture && d < bestDist) {
                bestDist = d;
                bestTime = p;
                bestOffset = offset;
            }
        }
    }
    if (!bestTime)
        return proposed;
    m_heldOffset = bestOffset;
    m_targetTime = *bestTime;
    return *bestTime - bestOffset;
}

void EditorTimelineMagneticSnap::validate(const QVector<double> &edges) {
    if (!m_targetTime)
        return;
    for (double e : edges)
        if (std::abs(e - *m_targetTime) < 0.0001)
            return;
    release();
}

// MARK: - Timeline Clip Math

std::optional<ZoomClip> EditorTimelineMath::fitZoomClip(double start, double end,
                                                        const QVector<ZoomClip> &existing,
                                                        double duration, double scale,
                                                        CompositionPoint focus, ZoomOrigin origin,
                                                        ZoomEasingPreset easing,
                                                        double transitionDuration) {
    if (!std::isfinite(duration) || duration <= 0.0)
        return std::nullopt;
    const double rawStart = std::clamp(std::min(start, end), 0.0, duration);
    QVector<ZoomClip> ordered = existing;
    normalizeZoomOrder(ordered);
    const ZoomClip *prev = nullptr;
    const ZoomClip *next = nullptr;
    for (const auto &c : ordered) {
        if (c.startTime <= rawStart)
            prev = &c;
        else if (!next)
            next = &c;
    }
    const double lowerTouch = prev ? prev->endTime : 0.0;
    const double upper = next ? next->startTime : duration;
    if (upper - lowerTouch <= 0.001)
        return std::nullopt;

    double s = std::clamp(std::min(start, end), lowerTouch, upper);
    const bool isClick = std::abs(end - start) < kMinimumEffectDuration;
    const double requestedLength =
        isClick ? std::min(1.5, std::max(duration * 0.2, 0.6))
                : std::max(std::abs(end - start), kMinimumEffectDuration);
    double e = s + requestedLength;
    if (e > upper) {
        e = upper;
        const double shifted = std::max(e - requestedLength, lowerTouch);
        s = (upper - shifted >= kMinimumEffectDuration) ? shifted : lowerTouch;
    }
    if (e - s < kMinimumEffectDuration - 0.0001 || e - s <= 0.001)
        return std::nullopt;
    const double fittedExit = std::min(transitionDuration, std::max(upper - e, 0.0));
    ZoomClip clip;
    clip.startTime = s;
    clip.endTime = e;
    clip.scale = scale;
    clip.focus = focus;
    clip.origin = origin;
    clip.easing = easing;
    clip.enterDuration = transitionDuration;
    clip.exitDuration = fittedExit;
    clip.preferredEnterDuration = transitionDuration;
    clip.preferredExitDuration = transitionDuration;
    return clip;
}

ZoomClip EditorTimelineMath::movingZoomClip(const ZoomClip &origin, double proposedStart,
                                            const QVector<ZoomClip> &existing, double duration,
                                            double defaultExit) {
    const ZoomClip *prev = nullptr;
    const ZoomClip *next = nullptr;
    for (const auto &c : existing) {
        if (c.id == origin.id)
            continue;
        if (zoomPrecedes(c, origin)) {
            if (!prev || zoomPrecedes(*prev, c))
                prev = &c;
        } else {
            if (!next || zoomPrecedes(c, *next))
                next = &c;
        }
    }
    const double prevEnd = prev ? std::max(prev->endTime, 0.0) : 0.0;
    const double nextStart = std::min(next ? next->startTime : duration, duration);
    const double len = origin.duration();
    const double upper = nextStart - len;
    if (upper < prevEnd - 0.0001)
        return origin;

    const double chosen = std::clamp(proposedStart, prevEnd, std::max(upper, prevEnd));
    ZoomClip moved = origin;
    moved.preserveTransitionIntent(defaultExit);
    moved.startTime = chosen;
    moved.endTime = chosen + len;
    return moved;
}

ZoomClip EditorTimelineMath::resizingZoomClip(const ZoomClip &origin, bool leading,
                                              double proposedEdge,
                                              const QVector<ZoomClip> &existing, double duration,
                                              double defaultExit) {
    const ZoomClip *prev = nullptr;
    const ZoomClip *next = nullptr;
    for (const auto &c : existing) {
        if (c.id == origin.id)
            continue;
        if (zoomPrecedes(c, origin)) {
            if (!prev || zoomPrecedes(*prev, c))
                prev = &c;
        } else {
            if (!next || zoomPrecedes(c, *next))
                next = &c;
        }
    }
    const double prevEnd = prev ? std::max(prev->endTime, 0.0) : 0.0;
    const double nextStart = std::min(next ? next->startTime : duration, duration);

    ZoomClip resized = origin;
    resized.preserveTransitionIntent(defaultExit);
    if (leading) {
        const double upper = origin.endTime - kMinimumEffectDuration;
        if (upper < prevEnd - 0.0001)
            return origin;
        const double chosen = std::clamp(proposedEdge, prevEnd, upper);
        resized.startTime = chosen;
        if (std::abs(resized.startTime - origin.startTime) > 1e-6) {
            resized.enterDuration = std::min(resized.requestedEnterDuration(), resized.duration());
            resized.enterProgressOffset = 0.0;
        }
    } else {
        const double lower = origin.startTime + kMinimumEffectDuration;
        if (nextStart < lower - 0.0001)
            return origin;
        const double chosen = std::clamp(proposedEdge, lower, nextStart);
        resized.endTime = chosen;
        if (std::abs(resized.endTime - origin.endTime) > 1e-6)
            resized.exitProgressOffset = 0.0;
    }
    return resized;
}

QVector<ZoomClip> EditorTimelineMath::exitNormalizations(const QString &editedId,
                                                         const QVector<ZoomClip> &clips,
                                                         double defaultExit) {
    const auto it = std::find_if(clips.cbegin(), clips.cend(),
                                 [&](const ZoomClip &c) { return c.id == editedId; });
    if (it == clips.cend())
        return {};
    const ZoomClip &edited = *it;
    const ZoomClip *pred = nullptr;
    const ZoomClip *succ = nullptr;
    for (const auto &c : clips) {
        if (c.id == editedId)
            continue;
        if (zoomPrecedes(c, edited)) {
            if (!pred || zoomPrecedes(*pred, c))
                pred = &c;
        } else {
            if (!succ || zoomPrecedes(c, *succ))
                succ = &c;
        }
    }
    QVector<ZoomClip> patches;
    const auto check = [&](const ZoomClip &clip, const ZoomClip *next) {
        const bool touches =
            next && std::abs(next->startTime - clip.endTime) <= zoomAdjacencyTolerance;
        if (touches)
            return;
        const double requested = clip.requestedExitDuration(defaultExit);
        const double available = next ? (next->startTime - clip.endTime) : requested;
        ZoomClip patched = clip;
        patched.preserveTransitionIntent(defaultExit);
        patched.exitDuration = std::min(requested, std::max(available, 0.0));
        if (patched.exitDuration > clip.exitDuration + 1e-6)
            patched.exitProgressOffset = 0.0;
        if (patched != clip)
            patches.push_back(patched);
    };
    check(edited, succ);
    if (pred)
        check(*pred, &edited);
    return patches;
}

std::optional<std::pair<ZoomClip, ZoomClip>>
EditorTimelineMath::splitZoomClip(const ZoomClip &clip, double atTime, double minimumDuration) {
    const double t = std::clamp(atTime, clip.startTime, clip.endTime);
    if (t - clip.startTime < minimumDuration || clip.endTime - t < minimumDuration)
        return std::nullopt;
    ZoomClip left = clip;
    left.preserveTransitionIntent();
    left.endTime = t;
    left.exitDuration = 0.0;
    ZoomClip right = clip;
    right.preserveTransitionIntent();
    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    right.startTime = t;
    right.enterDuration = std::max(clip.enterDuration, 0.15);
    return std::make_pair(left, right);
}

TransitionTiming EditorTimelineMath::adjustedMotionTiming(const TransitionTiming &original,
                                                          TimelineEdgeMode mode, double delta,
                                                          const MotionTimelineBounds &bounds,
                                                          double timelineDuration) {
    if (!std::isfinite(delta) || !std::isfinite(timelineDuration) || timelineDuration <= 0.0)
        return original;
    const double prevEnd = std::max(bounds.previousEnd, 0.0);
    const double nextStart = std::clamp(bounds.nextStart, 0.0, timelineDuration);
    TransitionTiming timing = original;
    timing.preserveTransitionIntent();

    if (mode == TimelineEdgeMode::move) {
        const double upper = nextStart - original.duration;
        if (upper < prevEnd - 0.0001)
            return original;
        timing.startTime = std::clamp(original.startTime + delta, prevEnd, std::max(upper, prevEnd));
    } else if (mode == TimelineEdgeMode::leading) {
        const double upper = original.endTime() - kMinimumEffectDuration;
        if (upper < prevEnd - 0.0001)
            return original;
        const double chosen = std::clamp(original.startTime + delta, prevEnd, std::max(upper, prevEnd));
        timing.startTime = chosen;
        timing.duration = original.endTime() - chosen;
    } else {
        const double lower = original.startTime + kMinimumEffectDuration;
        const double chosen = std::clamp(original.endTime() + delta, lower, std::max(nextStart, lower));
        timing.duration = chosen - original.startTime;
    }

    if (std::abs(timing.startTime - original.startTime) > 1e-6) {
        timing.leadInDuration = std::min(timing.requestedLeadInDuration(), timing.duration);
        timing.leadInProgressOffset = 0.0;
    }
    if (std::abs(timing.endTime() - original.endTime()) > 1e-6)
        timing.returnProgressOffset = 0.0;
    return timing;
}

std::optional<std::pair<TransitionTiming, TransitionTiming>>
EditorTimelineMath::splitMotionTiming(const TransitionTiming &timing, double atTime,
                                      double minimumDuration) {
    const double t = std::clamp(atTime, timing.startTime, timing.endTime());
    if (t - timing.startTime < minimumDuration || timing.endTime() - t < minimumDuration)
        return std::nullopt;
    TransitionTiming left = timing;
    left.preserveTransitionIntent();
    left.duration = t - timing.startTime;
    left.returnDuration = 0.0;
    TransitionTiming right = timing;
    right.preserveTransitionIntent();
    right.startTime = t;
    right.duration = timing.endTime() - t;
    right.leadInDuration = std::min(std::max(timing.leadInDuration, 0.15), right.duration);
    return std::make_pair(left, right);
}

void EditorTimelineMath::normalizeZoomOrder(QVector<ZoomClip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), zoomPrecedes);
}

void EditorTimelineMath::normalizeScreenMotionOrder(QVector<ScreenMotionClip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const ScreenMotionClip &a, const ScreenMotionClip &b) {
        return a.timing.startTime == b.timing.startTime ? a.id < b.id : a.timing.startTime < b.timing.startTime;
    });
}

void EditorTimelineMath::normalizeCameraMotionOrder(QVector<CameraMotionClip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const CameraMotionClip &a, const CameraMotionClip &b) {
        return a.timing.startTime == b.timing.startTime ? a.id < b.id : a.timing.startTime < b.timing.startTime;
    });
}

// MARK: - EditorTimelineController

namespace {
class WindowsVoiceoverBackend final : public VoiceoverRecorderBackend {
  public:
    bool start(const QString &outputPath, QString *errorOut) override {
        try {
            m_recorder.start(outputPath);
            return true;
        } catch (const std::exception &e) {
            if (errorOut)
                *errorOut = QString::fromUtf8(e.what());
            return false;
        }
    }
    double currentPeakLevel() const override {
        return std::clamp(m_recorder.normalizedInputLevel(), 0.0, 1.0);
    }
    void stop() override {
        try {
            m_recorder.stop();
        } catch (...) {
        }
    }

  private:
    WindowsMicrophoneRecorder m_recorder;
};
} // namespace

EditorTimelineController::EditorTimelineController(AppPreferences *preferences, QObject *parent)
    : QObject(parent), m_preferences(preferences) {
    m_waveformAnalyzer = [](const QString &path, qsizetype sampleCount,
                            const std::function<bool()> &cancelled) {
        return MediaAnalyzer::waveform(path, sampleCount, cancelled);
    };
    m_voiceoverFactory = []() -> std::unique_ptr<VoiceoverRecorderBackend> {
        return std::make_unique<WindowsVoiceoverBackend>();
    };
    m_agentFeedbackTimer = new QTimer(this);
    m_agentFeedbackTimer->setSingleShot(true);
    connect(m_agentFeedbackTimer, &QTimer::timeout, this,
            &EditorTimelineController::clearAgentTimelineFeedback);
}

EditorTimelineController::~EditorTimelineController() {
    cancelVoiceoverRecording();
}

void EditorTimelineController::bind(std::shared_ptr<const EditorSessionContext> context,
                                    EditorStore *store, EditorMediaSession *mediaSession,
                                    EditorPlaybackController *playback) {
    unbind();
    m_context = std::move(context);
    m_store = store;
    m_mediaSession = mediaSession;
    m_playback = playback;
    if (m_playback) {
        connect(m_playback, &EditorPlaybackController::stateChanged, this, [this] {
            if (m_playback && !m_playback->isPlaying() && sourceDisplaySize().width() >= 3840) {
                m_failedFilmstripTimes.clear();
                ++m_filmstripRevision;
                emit filmstripChanged();
            }
        });
    }
    if (m_preferences && m_store) {
        m_zoom = clampedTimelineZoom(m_preferences->timelineZoom(m_store->project()));
        m_trackVisibility = m_preferences->timelineTrackVisibility(m_store->project());
    }
    reloadWaveforms();
    emit timelineChanged();
    emit zoomChanged();
    emit visibilityChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::unbind() {
    cancelVoiceoverRecording();
    cancelActiveGesture();
    clearAgentTimelineFeedback();
    m_previewCache.clear();
    if (m_playback)
        disconnect(m_playback, nullptr, this, nullptr);
    m_context.reset();
    m_store = nullptr;
    m_mediaSession = nullptr;
    m_playback = nullptr;
    m_selectedPrimaryIds.clear();
    m_multiSelection.clear();
    m_audioTrackVisible = false;
    m_subtitleTrackVisible = false;
    m_systemWaveform.reset();
    m_micWaveform.reset();
    m_inflightFilmstripTimes.clear();
    m_failedFilmstripTimes.clear();
    ++m_waveformGen;
    emit preRenderChanged();
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::refreshFromProject() {
    if (m_store && m_store->selection() &&
        m_store->selection()->kind == EditorSelection::Kind::primarySegment) {
        const QString id = m_store->selection()->id;
        if (!m_selectedPrimaryIds.contains(id))
            m_selectedPrimaryIds = {id};
    } else if (m_multiSelection.isEmpty()) {
        m_selectedPrimaryIds.clear();
    }
    if (m_store && !m_store->previewProject().timeline.audioClips.isEmpty())
        m_audioTrackVisible = true;
    if (m_store && !m_store->previewProject().timeline.subtitleCues.isEmpty())
        m_subtitleTrackVisible = true;
    if (m_store && m_previewCache.invalidateStaleRanges(m_store->previewProject()) > 0)
        emit preRenderChanged();
    m_hasCachedTimeEditability = false;
    emit timelineChanged();
    emit visibilityChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::refreshFromMedia() {
    reloadWaveforms();
    m_hasCachedTimeEditability = false;
    emit timelineChanged();
    emit visibilityChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::notifyPlaybackTimeChanged() {
    emit playbackTimeChanged();
    const bool nextCanSplit = canSplit();
    const bool nextCanFreeze = canFreeze();
    const bool nextCanDelete = canDelete();
    QString nextActiveSegmentId;
    if (m_playback) {
        const double t = m_playback->outputTime();
        if (const auto map = currentTimelineMap()) {
            for (const auto &seg : map->segments()) {
                if (t >= seg.outputStart - 1e-6 && t <= seg.outputEnd() + 1e-6) {
                    nextActiveSegmentId = seg.id;
                    break;
                }
            }
        }
    }
    if (!m_hasCachedTimeEditability || m_cachedCanSplit != nextCanSplit ||
        m_cachedCanFreeze != nextCanFreeze || m_cachedCanDelete != nextCanDelete ||
        m_cachedActiveSegmentId != nextActiveSegmentId) {
        m_hasCachedTimeEditability = true;
        m_cachedCanSplit = nextCanSplit;
        m_cachedCanFreeze = nextCanFreeze;
        m_cachedCanDelete = nextCanDelete;
        m_cachedActiveSegmentId = nextActiveSegmentId;
        m_inPlaybackTimeNotify = true;
        emit selectionOrTimeChanged();
        m_inPlaybackTimeNotify = false;
    }
}

double EditorTimelineController::fullSourceDuration() const {
    if (!m_mediaSession)
        return 0.0;
    const auto &inv = m_mediaSession->inventories().source;
    return inv.videoTimeRange ? inv.videoTimeRange->duration : inv.duration;
}

std::optional<TimelineMap> EditorTimelineController::currentTimelineMap() const {
    if (!m_store)
        return std::nullopt;
    const double srcDur = fullSourceDuration();
    if (srcDur > 0.0) {
        try {
            QHash<QString, double> durations;
            durations.insert(QString::fromLatin1(kPrimaryRecordingSourceId), srcDur);
            for (const auto &s : m_store->previewProject().additionalSources)
                if (s.duration > 0.0)
                    durations.insert(s.id, s.duration);
            return TimelineMap(durations,
                               m_store->previewProject().timeline.sourceSequence.segments);
        } catch (...) {
        }
    }
    if (m_mediaSession && m_mediaSession->mediaPlan())
        return m_mediaSession->mediaPlan()->timeline;
    return std::nullopt;
}

double EditorTimelineController::duration() const {
    if (const auto map = currentTimelineMap())
        if (map->duration() > 0.0)
            return map->duration();
    if (m_mediaSession && m_mediaSession->outputDuration() > 0.0)
        return m_mediaSession->outputDuration();
    return 0.0;
}

bool EditorTimelineController::snappingEnabled() const {
    return m_preferences &&
           m_preferences->value(QStringLiteral("editorTimelineSnappingEnabled"), false).toBool();
}

void EditorTimelineController::setSnappingEnabled(bool enabled) {
    if (!m_preferences || snappingEnabled() == enabled)
        return;
    m_preferences->setValue(QStringLiteral("editorTimelineSnappingEnabled"), enabled);
    if (!enabled) {
        m_snap.reset();
        emit snapChanged();
    }
    emit preferencesChanged();
}

bool EditorTimelineController::hoverPreviewEnabled() const {
    return m_preferences && m_preferences->timelineHoverPreviewEnabled();
}

void EditorTimelineController::setHoverPreviewEnabled(bool enabled) {
    if (!m_preferences || hoverPreviewEnabled() == enabled)
        return;
    m_preferences->setValue(QStringLiteral("editor.timelineHoverPreviewEnabled"), enabled);
    emit preferencesChanged();
}

bool EditorTimelineController::usesWaveformClips() const {
    return m_preferences &&
           m_preferences->value(QStringLiteral("cn.laogou.dogsc.editor.waveform-clips"), false)
               .toBool();
}

void EditorTimelineController::setUsesWaveformClips(bool enabled) {
    if (!m_preferences || usesWaveformClips() == enabled)
        return;
    m_preferences->setValue(QStringLiteral("cn.laogou.dogsc.editor.waveform-clips"), enabled);
    emit preferencesChanged();
}

bool EditorTimelineController::labelsCollapsed() const {
    return m_preferences &&
           m_preferences->value(QStringLiteral("editor.timeline.labelsCollapsed"), false).toBool();
}

void EditorTimelineController::setLabelsCollapsed(bool collapsed) {
    if (!m_preferences || labelsCollapsed() == collapsed)
        return;
    m_preferences->setValue(QStringLiteral("editor.timeline.labelsCollapsed"), collapsed);
    emit preferencesChanged();
}

bool EditorTimelineController::showsZoomTrack() const {
    return (m_trackVisibility & EditorTimelineTrackVisibility::zoomVisible) != 0;
}

bool EditorTimelineController::showsScreenMotionTrack() const {
    return (m_trackVisibility & EditorTimelineTrackVisibility::screenMotionVisible) != 0;
}

bool EditorTimelineController::showsCameraMotionTrack() const {
    return hasCameraTrack() &&
           (m_trackVisibility & EditorTimelineTrackVisibility::cameraMotionVisible) != 0;
}

bool EditorTimelineController::showsOverlayTrack() const {
    return (m_trackVisibility & EditorTimelineTrackVisibility::overlaysVisible) != 0;
}

bool EditorTimelineController::showsAudioTrack() const {
    return m_audioTrackVisible || (m_store && !m_store->previewProject().timeline.audioClips.isEmpty());
}

bool EditorTimelineController::showsSubtitleTrack() const {
    return m_subtitleTrackVisible ||
           (m_store && !m_store->previewProject().timeline.subtitleCues.isEmpty());
}

int EditorTimelineController::visibleOptionalTrackCount() const {
    int count = 0;
    if (showsZoomTrack()) ++count;
    if (showsScreenMotionTrack()) ++count;
    if (showsCameraMotionTrack()) ++count;
    if (showsOverlayTrack()) ++count;
    if (showsAudioTrack()) ++count;
    if (showsSubtitleTrack()) ++count;
    return count;
}

bool EditorTimelineController::hasAudioWaveforms() const {
    if (!m_mediaSession)
        return false;
    const auto inv = m_mediaSession->inventories();
    return inv.source.hasAudio() || inv.microphone.hasAudio();
}

bool EditorTimelineController::hasCameraTrack() const {
    return m_mediaSession && m_mediaSession->inventories().camera.hasVideo();
}

void EditorTimelineController::setTrackVisible(const QString &trackName, bool visible) {
    qint64 bit = 0;
    if (trackName == QLatin1String("zoom"))
        bit = EditorTimelineTrackVisibility::zoomVisible;
    else if (trackName == QLatin1String("screenMotion"))
        bit = EditorTimelineTrackVisibility::screenMotionVisible;
    else if (trackName == QLatin1String("cameraMotion"))
        bit = EditorTimelineTrackVisibility::cameraMotionVisible;
    else if (trackName == QLatin1String("overlays"))
        bit = EditorTimelineTrackVisibility::overlaysVisible;
    else if (trackName == QLatin1String("audio")) {
        if (m_audioTrackVisible != visible) {
            m_audioTrackVisible = visible;
            emit visibilityChanged();
            emit timelineChanged();
        }
        return;
    } else if (trackName == QLatin1String("subtitle")) {
        if (m_subtitleTrackVisible != visible) {
            m_subtitleTrackVisible = visible;
            emit visibilityChanged();
            emit timelineChanged();
        }
        return;
    } else
        return;

    const qint64 next = visible ? (m_trackVisibility | bit) : (m_trackVisibility & ~bit);
    if (next == m_trackVisibility)
        return;
    cancelActiveGesture();
    m_trackVisibility = next;
    if (m_preferences && m_store)
        m_preferences->rememberTimelineTrackVisibility(m_trackVisibility, m_store->project());
    // Restore selection if its lane was just hidden.
    if (!visible && m_store && m_store->selection()) {
        const auto kind = m_store->selection()->kind;
        if ((bit == EditorTimelineTrackVisibility::zoomVisible && kind == EditorSelection::Kind::zoom) ||
            (bit == EditorTimelineTrackVisibility::screenMotionVisible &&
             kind == EditorSelection::Kind::screenMotion) ||
            (bit == EditorTimelineTrackVisibility::cameraMotionVisible &&
             kind == EditorSelection::Kind::cameraMotion) ||
            (bit == EditorTimelineTrackVisibility::overlaysVisible &&
             (kind == EditorSelection::Kind::mosaic || kind == EditorSelection::Kind::sticker ||
              kind == EditorSelection::Kind::videoClip || kind == EditorSelection::Kind::animation))) {
            m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
        }
    }
    emit visibilityChanged();
    emit timelineChanged();
}

void EditorTimelineController::toggleTrack(const QString &trackName) {
    if (trackName == QLatin1String("zoom")) setTrackVisible(trackName, !showsZoomTrack());
    else if (trackName == QLatin1String("screenMotion")) setTrackVisible(trackName, !showsScreenMotionTrack());
    else if (trackName == QLatin1String("cameraMotion")) setTrackVisible(trackName, !showsCameraMotionTrack());
    else if (trackName == QLatin1String("overlays")) setTrackVisible(trackName, !showsOverlayTrack());
    else if (trackName == QLatin1String("audio")) setTrackVisible(trackName, !showsAudioTrack());
    else if (trackName == QLatin1String("subtitle")) setTrackVisible(trackName, !showsSubtitleTrack());
}

void EditorTimelineController::setZoom(double value) {
    const double clamped = clampedTimelineZoom(value);
    if (std::abs(clamped - m_zoom) < 1e-4)
        return;
    m_zoom = clamped;
    persistZoom();
    emit zoomChanged();
}

void EditorTimelineController::zoomIn() {
    setZoom(m_zoom * 1.4);
}

void EditorTimelineController::zoomOut() {
    setZoom(m_zoom / 1.4);
}

void EditorTimelineController::zoomToFit() {
    setZoom(1.0);
}

double EditorTimelineController::wheelZoomTarget(double deltaY) const {
    return timelineWheelTargetZoom(m_zoom, deltaY);
}

void EditorTimelineController::persistZoom() {
    if (m_preferences && m_store)
        m_preferences->rememberTimelineZoom(m_zoom, m_store->project());
}

bool EditorTimelineController::isMultiSelected(EditorSelection::Kind kind,
                                               const QString &id) const {
    if (kind == EditorSelection::Kind::primarySegment)
        return m_selectedPrimaryIds.contains(id);
    for (const auto &item : m_multiSelection)
        if (item.kind == kind && item.id == id)
            return true;
    return false;
}

int EditorTimelineController::multiSelectedCount() const {
    const int nonPrimary = int(m_multiSelection.size());
    const int primary = int(m_selectedPrimaryIds.size());
    if (nonPrimary == 0 && primary <= 1)
        return 0;
    return nonPrimary + primary;
}

bool EditorTimelineController::hasMultiSelection() const {
    return multiSelectedCount() > 1;
}

bool EditorTimelineController::canDetachSelectedAudio() const {
    if (!m_store || !m_store->selection())
        return false;
    const auto sel = *m_store->selection();
    if (sel.kind != EditorSelection::Kind::primarySegment)
        return false;
    if (m_store->project().timeline.isPrimarySegmentAudioDetached(sel.id))
        return false;
    return hasAudioWaveforms();
}

bool EditorTimelineController::canReattachSelectedAudio() const {
    if (!m_store || !m_store->selection())
        return false;
    const auto sel = *m_store->selection();
    const auto &tl = m_store->project().timeline;
    if (sel.kind == EditorSelection::Kind::primarySegment)
        return tl.isPrimarySegmentAudioDetached(sel.id);
    if (sel.kind == EditorSelection::Kind::audioClip) {
        for (const auto &c : tl.audioClips)
            if (c.id == sel.id && c.videoOrigin && !c.videoOrigin->group.isEmpty())
                return true;
    }
    return false;
}

QVariantList EditorTimelineController::primarySegments() const {
    QVariantList result;
    const auto map = currentTimelineMap();
    if (!map || !m_store)
        return result;
    const auto &project = m_store->previewProject();
    const auto &overrides = project.timeline.primarySegmentAudioOverrides;
    const auto sel = m_store->selection();
    const auto &segs = map->segments();
    for (int i = 0; i < segs.size(); ++i) {
        const auto &seg = segs[i];
        const bool isSelected =
            sel && sel->kind == EditorSelection::Kind::primarySegment && sel->id == seg.id;
        const bool isMulti = m_selectedPrimaryIds.contains(seg.id);
        const auto ovIt = overrides.constFind(seg.id);
        const bool audioDetached =
            ovIt != overrides.cend() && ovIt->videoAudio && ovIt->videoAudio->isDetached();
        const bool muted =
            audioDetached || (ovIt != overrides.cend() && ovIt->isSystemMuted.value_or(false));
        int colorIndex = -1;
        QString sourceTitle = project.title;
        if (seg.isExternalMedia()) {
            sourceTitle = seg.mediaName.isEmpty() ? QStringLiteral("外部视频") : seg.mediaName;
            colorIndex = 4;
        } else if (const auto *src = project.findAdditionalSource(seg.sourceId)) {
            sourceTitle = src->title;
            colorIndex = src->colorIndex;
        }
        result.push_back(QVariantMap{
            {QStringLiteral("id"), seg.id},
            {QStringLiteral("index"), i},
            {QStringLiteral("outputStart"), seg.outputStart},
            {QStringLiteral("outputEnd"), seg.outputEnd()},
            {QStringLiteral("outputDuration"), seg.outputDuration()},
            {QStringLiteral("sourceStart"), seg.sourceStart},
            {QStringLiteral("sourceDuration"), seg.sourceDuration},
            {QStringLiteral("playbackRate"), seg.playbackRate},
            {QStringLiteral("sourceId"), seg.resolvedSourceId()},
            {QStringLiteral("sourceTitle"), sourceTitle},
            {QStringLiteral("colorIndex"), colorIndex},
            {QStringLiteral("isExternalMedia"), seg.isExternalMedia()},
            {QStringLiteral("audioDetached"), audioDetached},
            {QStringLiteral("selected"), isSelected},
            {QStringLiteral("multiSelected"), isMulti},
            {QStringLiteral("muted"), muted},
            {QStringLiteral("isFreezeFrame"), seg.isFreezeFrame},
        });
    }
    return result;
}

QVariantList EditorTimelineController::cutSeams() const {
    QVariantList result;
    const auto map = currentTimelineMap();
    if (!map || !m_store)
        return result;
    const auto &tl = m_store->previewProject().timeline;
    const double fullDur = fullSourceDuration();
    const auto &segs = map->segments();
    for (int i = 0; i + 1 < segs.size(); ++i) {
        const auto &prev = segs[i];
        const auto &next = segs[i + 1];
        const auto seam = inspectPrimarySeam(tl, prev.id, next.id, fullDur);
        result.push_back(QVariantMap{
            {QStringLiteral("previousId"), prev.id},
            {QStringLiteral("nextId"), next.id},
            {QStringLiteral("outputTime"), prev.outputEnd()},
            {QStringLiteral("sameSource"), seam.sameSource},
            {QStringLiteral("canMerge"), seam.canJoin},
            {QStringLiteral("hasGap"), seam.canRecoverGap},
            {QStringLiteral("gapDuration"), seam.gapDuration},
        });
    }
    return result;
}

QVariantList EditorTimelineController::zoomClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    auto clips = m_store->previewProject().timeline.zoomClips;
    EditorTimelineMath::normalizeZoomOrder(clips);
    for (const auto &c : clips) {
        const bool selected = sel && sel->kind == EditorSelection::Kind::zoom && sel->id == c.id;
        const QString origin =
            c.origin == ZoomOrigin::manual ? QStringLiteral("手动") : QStringLiteral("自动");
        result.push_back(QVariantMap{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("startTime"), c.startTime},
            {QStringLiteral("endTime"), c.endTime},
            {QStringLiteral("scale"), c.scale},
            {QStringLiteral("scaleLabel"), compactNumber(c.scale, 1) + QStringLiteral("×")},
            {QStringLiteral("originLabel"), origin},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"), isMultiSelected(EditorSelection::Kind::zoom, c.id)},
        });
    }
    return result;
}

QVariantList EditorTimelineController::screenMotionClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    auto clips = m_store->previewProject().timeline.screenMotionClips;
    EditorTimelineMath::normalizeScreenMotionOrder(clips);
    for (const auto &c : clips) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::screenMotion && sel->id == c.id;
        result.push_back(QVariantMap{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("startTime"), c.timing.startTime},
            {QStringLiteral("endTime"), c.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::screenMotion, c.id)},
            {QStringLiteral("label"), QStringLiteral("屏幕 3D")},
        });
    }
    return result;
}

QVariantList EditorTimelineController::cameraMotionClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    auto clips = m_store->previewProject().timeline.cameraMotionClips;
    EditorTimelineMath::normalizeCameraMotionOrder(clips);
    for (const auto &c : clips) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::cameraMotion && sel->id == c.id;
        result.push_back(QVariantMap{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("startTime"), c.timing.startTime},
            {QStringLiteral("endTime"), c.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::cameraMotion, c.id)},
            {QStringLiteral("label"), QStringLiteral("摄像运动")},
        });
    }
    return result;
}

QVariantList EditorTimelineController::overlayClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    const auto &tl = m_store->previewProject().timeline;
    for (const auto &m : tl.mosaicClips) {
        const bool selected = sel && sel->kind == EditorSelection::Kind::mosaic && sel->id == m.id;
        const QString lbl = m.style == MosaicEffectStyle::spotlight ? QStringLiteral("突出")
                                                                    : QStringLiteral("柔化");
        result.push_back(QVariantMap{
            {QStringLiteral("id"), m.id},
            {QStringLiteral("kind"), QStringLiteral("mosaic")},
            {QStringLiteral("startTime"), m.timing.startTime},
            {QStringLiteral("endTime"), m.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::mosaic, m.id)},
            {QStringLiteral("aboveCamera"), true},
            {QStringLiteral("label"), lbl},
        });
    }
    for (const auto &s : tl.stickerClips) {
        const bool selected = sel && sel->kind == EditorSelection::Kind::sticker && sel->id == s.id;
        result.push_back(QVariantMap{
            {QStringLiteral("id"), s.id},
            {QStringLiteral("kind"), QStringLiteral("sticker")},
            {QStringLiteral("startTime"), s.timing.startTime},
            {QStringLiteral("endTime"), s.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::sticker, s.id)},
            {QStringLiteral("aboveCamera"), s.aboveCamera},
            {QStringLiteral("label"), QStringLiteral("贴图")},
        });
    }
    for (const auto &v : tl.videoClips) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::videoClip && sel->id == v.id;
        const QString speedTag = std::abs(v.playbackRate - 1.0) > 0.01
                                     ? QStringLiteral(" · %1×").arg(compactNumber(v.playbackRate, 1))
                                     : QString{};
        const QString baseName = v.name.isEmpty() ? QStringLiteral("画中画视频") : v.name;
        const QString title =
            v.isFreezeFrame ? QStringLiteral("定格 · %1").arg(baseName) : (baseName + speedTag);
        result.push_back(QVariantMap{
            {QStringLiteral("id"), v.id},
            {QStringLiteral("kind"), QStringLiteral("video")},
            {QStringLiteral("startTime"), v.timing.startTime},
            {QStringLiteral("endTime"), v.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::videoClip, v.id)},
            {QStringLiteral("aboveCamera"), v.aboveCamera},
            {QStringLiteral("playbackRate"), v.playbackRate},
            {QStringLiteral("cornerRadius"), v.cornerRadius},
            {QStringLiteral("volume"), v.volume},
            {QStringLiteral("isFreezeFrame"), v.isFreezeFrame},
            {QStringLiteral("label"), title},
        });
    }
    for (const auto &a : tl.animationClips) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::animation && sel->id == a.id;
        QString tmpl = QStringLiteral("lowerThird");
        switch (a.templateKind) {
        case AnimationTemplate::lowerThird: tmpl = QStringLiteral("lowerThird"); break;
        case AnimationTemplate::headline: tmpl = QStringLiteral("headline"); break;
        case AnimationTemplate::calloutBadge: tmpl = QStringLiteral("calloutBadge"); break;
        case AnimationTemplate::stepCounter: tmpl = QStringLiteral("stepCounter"); break;
        case AnimationTemplate::quoteCard: tmpl = QStringLiteral("quoteCard"); break;
        case AnimationTemplate::customHtml: tmpl = QStringLiteral("customHtml"); break;
        }
        result.push_back(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("kind"), QStringLiteral("animation")},
            {QStringLiteral("templateKind"), tmpl},
            {QStringLiteral("startTime"), a.timing.startTime},
            {QStringLiteral("endTime"), a.timing.endTime()},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::animation, a.id)},
            {QStringLiteral("aboveCamera"), a.aboveCamera},
            {QStringLiteral("label"), a.title.isEmpty() ? QStringLiteral("动效卡片") : a.title},
        });
    }
    for (const auto &e : tl.screenEffectClips) {
        const QString lbl = e.lens.texture ? QStringLiteral("特效 · %1").arg(lensTextureId(*e.lens.texture))
                                           : QStringLiteral("画面特效");
        result.push_back(QVariantMap{
            {QStringLiteral("id"), e.id},
            {QStringLiteral("kind"), QStringLiteral("screenEffect")},
            {QStringLiteral("startTime"), e.startTime},
            {QStringLiteral("endTime"), e.endTime()},
            {QStringLiteral("selected"), false},
            {QStringLiteral("multiSelected"), false},
            {QStringLiteral("aboveCamera"), true},
            {QStringLiteral("label"), lbl},
        });
    }
    if (m_mediaSession && m_mediaSession->prepared()) {
        for (const auto &marker : m_mediaSession->prepared()->plan().pointer.keyboardMarkers()) {
            const QString key = marker.key();
            const KeyboardHintEdit edit = tl.keyboardHintEdits.editForKey(key);
            if (edit.removed)
                continue;
            QString lbl = marker.activity.displayTitle();
            if (edit.hidden && edit.muted)
                lbl += QStringLiteral(" (隐藏·静音)");
            else if (edit.hidden)
                lbl += QStringLiteral(" (隐藏)");
            else if (edit.muted)
                lbl += QStringLiteral(" (静音)");
            result.push_back(QVariantMap{
                {QStringLiteral("id"), key},
                {QStringLiteral("kind"), QStringLiteral("keyboardHint")},
                {QStringLiteral("startTime"), marker.startTime},
                {QStringLiteral("endTime"), std::max(marker.endTime, marker.startTime + 0.35)},
                {QStringLiteral("selected"), false},
                {QStringLiteral("multiSelected"), false},
                {QStringLiteral("aboveCamera"), true},
                {QStringLiteral("hidden"), edit.hidden},
                {QStringLiteral("muted"), edit.muted},
                {QStringLiteral("isTyping"), marker.activity.isTyping()},
                {QStringLiteral("label"), lbl},
            });
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("startTime").toDouble() < b.toMap().value("startTime").toDouble();
    });
    return result;
}

QVariantList EditorTimelineController::keyboardHintClips() const {
    QVariantList result;
    if (!m_store || !m_mediaSession || !m_mediaSession->prepared())
        return result;
    const auto &edits = m_store->previewProject().timeline.keyboardHintEdits;
    for (const auto &marker : m_mediaSession->prepared()->plan().pointer.keyboardMarkers()) {
        const QString key = marker.key();
        const KeyboardHintEdit edit = edits.editForKey(key);
        if (edit.removed)
            continue;
        result.push_back(QVariantMap{
            {QStringLiteral("id"), key},
            {QStringLiteral("startTime"), marker.startTime},
            {QStringLiteral("endTime"), std::max(marker.endTime, marker.startTime + 0.35)},
            {QStringLiteral("hidden"), edit.hidden},
            {QStringLiteral("muted"), edit.muted},
            {QStringLiteral("isTyping"), marker.activity.isTyping()},
            {QStringLiteral("label"), marker.activity.displayTitle()},
        });
    }
    return result;
}

int EditorTimelineController::keyboardHintCount() const {
    return int(keyboardHintClips().size());
}

void EditorTimelineController::toggleKeyboardHintHidden(const QString &markerKey) {
    if (!m_store || markerKey.isEmpty())
        return;
    ProjectTimeline tl = m_store->project().timeline;
    KeyboardHintEdit edit = tl.keyboardHintEdits.editForKey(markerKey);
    edit.hidden = !edit.hidden;
    tl.keyboardHintEdits.setEditByKey(markerKey, edit);
    try {
        m_store->replaceTimeline(tl, edit.hidden ? QStringLiteral("隐藏键盘提示")
                                                 : QStringLiteral("显示键盘提示"));
    } catch (...) {
    }
}

void EditorTimelineController::toggleKeyboardHintMuted(const QString &markerKey) {
    if (!m_store || markerKey.isEmpty())
        return;
    ProjectTimeline tl = m_store->project().timeline;
    KeyboardHintEdit edit = tl.keyboardHintEdits.editForKey(markerKey);
    edit.muted = !edit.muted;
    tl.keyboardHintEdits.setEditByKey(markerKey, edit);
    try {
        m_store->replaceTimeline(tl, edit.muted ? QStringLiteral("静音键盘提示音效")
                                                : QStringLiteral("取消静音键盘提示音效"));
    } catch (...) {
    }
}

void EditorTimelineController::deleteKeyboardHint(const QString &markerKey) {
    if (!m_store || markerKey.isEmpty())
        return;
    ProjectTimeline tl = m_store->project().timeline;
    KeyboardHintEdit edit = tl.keyboardHintEdits.editForKey(markerKey);
    edit.removed = true;
    tl.keyboardHintEdits.setEditByKey(markerKey, edit);
    try {
        m_store->replaceTimeline(tl, QStringLiteral("删除键盘提示"));
    } catch (...) {
    }
}

QVariantList EditorTimelineController::screenEffectClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    for (const auto &e : m_store->previewProject().timeline.screenEffectClips) {
        result.push_back(QVariantMap{
            {QStringLiteral("id"), e.id},
            {QStringLiteral("startTime"), e.startTime},
            {QStringLiteral("endTime"), e.endTime()},
            {QStringLiteral("duration"), e.duration},
            {QStringLiteral("texture"), e.lens.texture ? lensTextureId(*e.lens.texture) : QStringLiteral("none")},
            {QStringLiteral("vignette"), e.lens.vignette},
            {QStringLiteral("depth"), e.lens.depth},
        });
    }
    return result;
}

QVariantList EditorTimelineController::audioClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    const auto &tl = m_store->previewProject().timeline;
    for (const auto &a : tl.audioClips) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::audioClip && sel->id == a.id;
        const bool isDetached = a.videoOrigin && !a.videoOrigin->group.isEmpty();
        QString label = a.name;
        if (label.isEmpty()) {
            if (isDetached)
                label = a.videoOrigin->microphone ? QStringLiteral("分离麦克风")
                                                  : QStringLiteral("分离系统音");
            else
                label = QStringLiteral("音频片段");
        }
        result.push_back(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("startTime"), a.timing.startTime},
            {QStringLiteral("endTime"), a.timing.endTime()},
            {QStringLiteral("duration"), a.timing.duration},
            {QStringLiteral("volume"), a.volume},
            {QStringLiteral("isMuted"), a.isMuted},
            {QStringLiteral("fadeIn"), a.fadeIn},
            {QStringLiteral("fadeOut"), a.fadeOut},
            {QStringLiteral("isDetached"), isDetached},
            {QStringLiteral("isMicrophone"), a.videoOrigin && a.videoOrigin->microphone},
            {QStringLiteral("group"), isDetached ? a.videoOrigin->group : QString{}},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::audioClip, a.id)},
            {QStringLiteral("label"), label},
        });
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("startTime").toDouble() < b.toMap().value("startTime").toDouble();
    });
    return result;
}

QVariantList EditorTimelineController::subtitleClips() const {
    QVariantList result;
    if (!m_store)
        return result;
    const auto sel = m_store->selection();
    const auto &tl = m_store->previewProject().timeline;
    for (const auto &s : tl.subtitleCues) {
        const bool selected =
            sel && sel->kind == EditorSelection::Kind::subtitle && sel->id == s.id;
        QString label = s.text.simplified();
        if (label.isEmpty())
            label = QStringLiteral("字幕");
        result.push_back(QVariantMap{
            {QStringLiteral("id"), s.id},
            {QStringLiteral("startTime"), s.timing.startTime},
            {QStringLiteral("endTime"), s.timing.endTime()},
            {QStringLiteral("duration"), s.timing.duration},
            {QStringLiteral("text"), s.text},
            {QStringLiteral("secondaryText"), s.secondaryText.value_or(QString{})},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("multiSelected"),
             isMultiSelected(EditorSelection::Kind::subtitle, s.id)},
            {QStringLiteral("label"), label},
        });
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("startTime").toDouble() < b.toMap().value("startTime").toDouble();
    });
    return result;
}

QVariantList EditorTimelineController::recordingMarkers() const {
    QVariantList result;
    const auto map = currentTimelineMap();
    if (!map || !m_store)
        return result;
    const double dur = map->duration();
    for (const auto &m : m_store->project().recordingMarkers) {
        const auto out = map->outputTime(m.sourceTime);
        if (!out)
            continue;
        const double startOut = std::clamp(*out, 0.0, dur);
        const double spanDur = m.isRange() ? std::min(m.duration, std::max(0.0, dur - startOut)) : 0.0;
        const double endOut = startOut + spanDur;
        const QString displayLabel =
            m.label.trimmed().isEmpty() ? QStringLiteral("标记 %1").arg(m.number) : m.label.trimmed();
        result.push_back(QVariantMap{
            {QStringLiteral("id"), m.id},
            {QStringLiteral("number"), m.number},
            {QStringLiteral("outputTime"), startOut},
            {QStringLiteral("duration"), spanDur},
            {QStringLiteral("endTime"), endOut},
            {QStringLiteral("isRange"), spanDur > 1e-4},
            {QStringLiteral("kind"), m.resolvedKind()},
            {QStringLiteral("label"), displayLabel},
            {QStringLiteral("rawLabel"), m.label},
            {QStringLiteral("timestamp"), EditorTransportFormat::timestamp(startOut)},
        });
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("outputTime").toDouble() < b.toMap().value("outputTime").toDouble();
    });
    return result;
}

QVariantList EditorTimelineController::overviewMarkers() const {
    QVariantList result;
    const double dur = duration();
    if (!m_store || dur <= 0.0)
        return result;
    const auto &tl = m_store->previewProject().timeline;
    const auto push = [&](double s, double e, const QString &role) {
        result.push_back(QVariantMap{
            {QStringLiteral("start"), std::clamp(s / dur, 0.0, 1.0)},
            {QStringLiteral("end"), std::clamp(e / dur, 0.0, 1.0)},
            {QStringLiteral("role"), role},
        });
    };
    for (const auto &c : tl.zoomClips)
        push(c.startTime, c.endTime, QStringLiteral("zoom"));
    for (const auto &c : tl.screenMotionClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("screenMotion"));
    for (const auto &c : tl.cameraMotionClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("cameraMotion"));
    for (const auto &c : tl.mosaicClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("overlay"));
    for (const auto &c : tl.stickerClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("overlay"));
    for (const auto &c : tl.videoClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("overlay"));
    for (const auto &c : tl.animationClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("overlay"));
    for (const auto &c : tl.audioClips)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("audio"));
    for (const auto &c : tl.subtitleCues)
        push(c.timing.startTime, c.timing.endTime(), QStringLiteral("subtitle"));
    return result;
}

int EditorTimelineController::zoomCount() const {
    return m_store ? int(m_store->previewProject().timeline.zoomClips.size()) : 0;
}

int EditorTimelineController::screenMotionCount() const {
    return m_store ? int(m_store->previewProject().timeline.screenMotionClips.size()) : 0;
}

int EditorTimelineController::cameraMotionCount() const {
    return m_store ? int(m_store->previewProject().timeline.cameraMotionClips.size()) : 0;
}

int EditorTimelineController::overlayCount() const {
    if (!m_store)
        return 0;
    const auto &tl = m_store->previewProject().timeline;
    return int(tl.mosaicClips.size() + tl.stickerClips.size() + tl.videoClips.size() +
               tl.animationClips.size() + tl.screenEffectClips.size());
}

int EditorTimelineController::screenEffectCount() const {
    return m_store ? int(m_store->previewProject().timeline.screenEffectClips.size()) : 0;
}

int EditorTimelineController::audioClipCount() const {
    return m_store ? int(m_store->previewProject().timeline.audioClips.size()) : 0;
}

int EditorTimelineController::subtitleCount() const {
    return m_store ? int(m_store->previewProject().timeline.subtitleCues.size()) : 0;
}

bool EditorTimelineController::canSplit() const {
    if (!m_store || !m_playback)
        return false;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    const auto &tl = m_store->project().timeline;
    if (sel) {
        using K = EditorSelection::Kind;
        if (sel->kind == K::zoom) {
            for (const auto &c : tl.zoomClips)
                if (c.id == sel->id)
                    return EditorTimelineMath::splitZoomClip(c, t).has_value();
            return false;
        }
        if (sel->kind == K::screenMotion) {
            for (const auto &c : tl.screenMotionClips)
                if (c.id == sel->id)
                    return EditorTimelineMath::splitMotionTiming(c.timing, t).has_value();
            return false;
        }
        if (sel->kind == K::cameraMotion) {
            for (const auto &c : tl.cameraMotionClips)
                if (c.id == sel->id)
                    return EditorTimelineMath::splitMotionTiming(c.timing, t).has_value();
            return false;
        }
        if (sel->kind == K::mosaic) {
            for (const auto &c : tl.mosaicClips)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
        if (sel->kind == K::sticker) {
            for (const auto &c : tl.stickerClips)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
        if (sel->kind == K::videoClip) {
            for (const auto &c : tl.videoClips)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
        if (sel->kind == K::audioClip) {
            for (const auto &c : tl.audioClips)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
        if (sel->kind == K::subtitle) {
            for (const auto &c : tl.subtitleCues)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
        if (sel->kind == K::animation) {
            for (const auto &c : tl.animationClips)
                if (c.id == sel->id)
                    return t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01;
            return false;
        }
    }
    if (const auto map = currentTimelineMap()) {
        for (const auto &seg : map->segments())
            if (t > seg.outputStart + kMinimumPrimaryDuration &&
                seg.outputEnd() - t >= kMinimumPrimaryDuration)
                return true;
    }
    return false;
}

bool EditorTimelineController::canDelete() const {
    if (!m_store)
        return false;
    if (hasMultiSelection())
        return true;
    if (!m_store->selection())
        return false;
    using K = EditorSelection::Kind;
    switch (m_store->selection()->kind) {
    case K::primarySegment: {
        const auto map = currentTimelineMap();
        return map && map->segments().size() > 1;
    }
    case K::zoom:
    case K::screenMotion:
    case K::cameraMotion:
    case K::mosaic:
    case K::sticker:
    case K::videoClip:
    case K::audioClip:
    case K::subtitle:
    case K::animation: return true;
    default: return false;
    }
}

bool EditorTimelineController::canCopySelectedClip() const {
    return m_store && EditorClipClipboard::isClipSelection(m_store->selection());
}

bool EditorTimelineController::hasCopiedClip() const {
    return EditorClipClipboard::shared().hasClip();
}

bool EditorTimelineController::canPasteAttributes() const {
    return m_store && EditorClipClipboard::shared().supportsAttributes(m_store->selection());
}

void EditorTimelineController::copySelectedClip() {
    if (!m_store || !m_context)
        return;
    try {
        EditorClipClipboard::shared().copy(m_store.get(), m_store->selection(), *m_context);
        emit clipboardChanged();
        emit selectionOrTimeChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

bool EditorTimelineController::pasteClipAtPlayhead() {
    const double t = m_playback ? m_playback->outputTime() : 0.0;
    return pasteClipAtTime(t, 1000.0);
}

bool EditorTimelineController::pasteClipAtTime(double outputTime, double documentWidth) {
    if (!m_store || !m_context || duration() <= 0.0)
        return false;
    if (m_playback)
        m_playback->pause();
    const int fps = std::max(m_store->project().capture.captureFrameRate, 1);
    const double frameDur = 1.0 / double(fps);
    const double edgeTol =
        snappingEnabled() ? 7.0 * duration() / std::max(documentWidth, 1.0) : 0.0;
    try {
        const auto pasted = EditorClipClipboard::shared().pasteClip(
            m_store.get(), *m_context, outputTime, duration(), frameDur, edgeTol);
        if (!pasted)
            return false;
        using K = EditorSelection::Kind;
        switch (pasted->selection.kind) {
        case K::zoom: setTrackVisible(QStringLiteral("zoom"), true); break;
        case K::screenMotion: setTrackVisible(QStringLiteral("screenMotion"), true); break;
        case K::cameraMotion: setTrackVisible(QStringLiteral("cameraMotion"), true); break;
        case K::mosaic:
        case K::sticker: setTrackVisible(QStringLiteral("overlays"), true); break;
        default: break;
        }
        if (m_playback)
            m_playback->seek(pasted->startTime, true);
        emit timelineChanged();
        emit selectionOrTimeChanged();
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

bool EditorTimelineController::pasteAttributesToSelection() {
    if (!m_store)
        return false;
    try {
        const bool ok =
            EditorClipClipboard::shared().pasteAttributes(m_store.get(), m_store->selection());
        if (ok) {
            emit timelineChanged();
            emit selectionOrTimeChanged();
        }
        return ok;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

QVariantList EditorTimelineController::availablePasteAttributes() const {
    return EditorClipClipboard::shared().availableAttributes();
}

int EditorTimelineController::pasteSelectedAttributesToSelection(const QStringList &attributeKeys) {
    if (!m_store || attributeKeys.isEmpty())
        return 0;
    QVector<EditorSelection> targets;
    if (!m_multiSelection.isEmpty()) {
        targets = m_multiSelection;
    } else if (const auto sel = m_store->selection()) {
        targets.push_back(*sel);
    }
    if (targets.isEmpty())
        return 0;
    try {
        const int applied = EditorClipClipboard::shared().pasteSelectedAttributes(
            m_store.get(), targets, attributeKeys);
        if (applied > 0) {
            emit timelineChanged();
            emit selectionOrTimeChanged();
        }
        return applied;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return 0;
    }
}

QString EditorTimelineController::splitHelp() const {
    if (m_store && m_store->selection()) {
        using K = EditorSelection::Kind;
        switch (m_store->selection()->kind) {
        case K::zoom: return QStringLiteral("在播放头处分割选中的缩放动画（S）");
        case K::screenMotion: return QStringLiteral("在播放头处分割选中的屏幕 3D（S）");
        case K::cameraMotion: return QStringLiteral("在播放头处分割选中的摄像运动（S）");
        case K::mosaic: return QStringLiteral("在播放头处分割选中的柔化/突出（S）");
        case K::sticker: return QStringLiteral("在播放头处分割选中的贴图（S）");
        case K::subtitle: return QStringLiteral("在播放头处分割选中的字幕（S）");
        case K::animation: return QStringLiteral("在播放头处分割选中的动效卡片（S）");
        default: break;
        }
    }
    return QStringLiteral("在播放头处分割主片段（S）；按住 Alt 点击片段可直接切开");
}

QString EditorTimelineController::deleteHelp() const {
    if (m_store && m_store->selection()) {
        using K = EditorSelection::Kind;
        switch (m_store->selection()->kind) {
        case K::primarySegment: return QStringLiteral("删除选中的主片段（D 或 Delete）");
        case K::zoom: return QStringLiteral("删除选中的缩放动画（D 或 Delete）");
        case K::screenMotion: return QStringLiteral("删除选中的屏幕 3D（D 或 Delete）");
        case K::cameraMotion: return QStringLiteral("删除选中的摄像运动（D 或 Delete）");
        case K::mosaic: return QStringLiteral("删除选中的柔化/突出（D 或 Delete）");
        case K::sticker: return QStringLiteral("删除选中的贴图（D 或 Delete）");
        case K::subtitle: return QStringLiteral("删除选中的字幕（D 或 Delete）");
        case K::animation: return QStringLiteral("删除选中的动效卡片（D 或 Delete）");
        default: break;
        }
    }
    return QStringLiteral("删除当前时间线选中项（D 或 Delete）");
}

void EditorTimelineController::revealSelectionIfNeeded(const EditorSelection &sel) {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const auto &tl = m_store->project().timeline;
    std::optional<std::pair<double, double>> span;
    using K = EditorSelection::Kind;
    if (sel.kind == K::zoom) {
        for (const auto &c : tl.zoomClips)
            if (c.id == sel.id) span = {c.startTime, c.endTime};
    } else if (sel.kind == K::screenMotion) {
        for (const auto &c : tl.screenMotionClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::cameraMotion) {
        for (const auto &c : tl.cameraMotionClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::mosaic) {
        for (const auto &c : tl.mosaicClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::sticker) {
        for (const auto &c : tl.stickerClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::videoClip) {
        for (const auto &c : tl.videoClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::audioClip) {
        for (const auto &c : tl.audioClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::subtitle) {
        for (const auto &c : tl.subtitleCues)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    } else if (sel.kind == K::animation) {
        for (const auto &c : tl.animationClips)
            if (c.id == sel.id) span = {c.timing.startTime, c.timing.endTime()};
    }
    if (span && (t < span->first || t > span->second))
        m_playback->seek((span->first + span->second) * 0.5, true);
}

void EditorTimelineController::selectPrimarySegment(const QString &id, bool shiftHeld,
                                                    bool ctrlHeld) {
    if (!m_store)
        return;
    if (!shiftHeld && !ctrlHeld)
        m_multiSelection.clear();
    if (ctrlHeld) {
        if (m_selectedPrimaryIds.contains(id) && m_selectedPrimaryIds.size() > 1)
            m_selectedPrimaryIds.remove(id);
        else
            m_selectedPrimaryIds.insert(id);
    } else if (shiftHeld && !m_selectedPrimaryIds.isEmpty()) {
        if (const auto map = currentTimelineMap()) {
            const auto &segs = map->segments();
            int anchor = -1, target = -1;
            for (int i = 0; i < segs.size(); ++i) {
                if (m_selectedPrimaryIds.contains(segs[i].id) && anchor < 0)
                    anchor = i;
                if (segs[i].id == id)
                    target = i;
            }
            if (anchor >= 0 && target >= 0) {
                const int lo = std::min(anchor, target), hi = std::max(anchor, target);
                for (int i = lo; i <= hi; ++i)
                    m_selectedPrimaryIds.insert(segs[i].id);
            }
        }
    } else {
        m_selectedPrimaryIds = {id};
    }
    m_store->setSelection(EditorSelection{EditorSelection::Kind::primarySegment, id});
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::selectZoom(const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    const EditorSelection sel{EditorSelection::Kind::zoom, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

void EditorTimelineController::selectScreenMotion(const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    const EditorSelection sel{EditorSelection::Kind::screenMotion, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

void EditorTimelineController::selectCameraMotion(const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    const EditorSelection sel{EditorSelection::Kind::cameraMotion, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

void EditorTimelineController::selectOverlay(const QString &kind, const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    if (kind == QLatin1String("screenEffect")) {
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
        return;
    }
    const EditorSelection::Kind k = kind == QLatin1String("sticker")
                                        ? EditorSelection::Kind::sticker
                                        : (kind == QLatin1String("video")
                                               ? EditorSelection::Kind::videoClip
                                               : (kind == QLatin1String("animation")
                                                      ? EditorSelection::Kind::animation
                                                      : EditorSelection::Kind::mosaic));
    const EditorSelection sel{k, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

QString EditorTimelineController::addAnimationAtPlayhead(const QString &templateKind,
                                                         const QString &title,
                                                         const QString &subtitle) {
    if (!m_store)
        return {};
    const double dur = duration();
    const double start =
        m_playback ? std::clamp(m_playback->outputTime(), 0.0, std::max(dur - 0.2, 0.0)) : 0.0;
    const double clipDur = dur > 0.2 ? std::clamp(3.0, 0.4, std::max(dur - start, 0.4)) : 3.0;
    AnimationClip clip;
    clip.timing = OverlayTiming{start, clipDur};
    if (templateKind == QLatin1String("headline"))
        clip.templateKind = AnimationTemplate::headline;
    else if (templateKind == QLatin1String("calloutBadge"))
        clip.templateKind = AnimationTemplate::calloutBadge;
    else if (templateKind == QLatin1String("stepCounter"))
        clip.templateKind = AnimationTemplate::stepCounter;
    else if (templateKind == QLatin1String("quoteCard"))
        clip.templateKind = AnimationTemplate::quoteCard;
    else if (templateKind == QLatin1String("customHtml"))
        clip.templateKind = AnimationTemplate::customHtml;
    else
        clip.templateKind = AnimationTemplate::lowerThird;
    clip.title = title.trimmed().isEmpty() ? QStringLiteral("重点标注") : title.trimmed();
    clip.subtitle = subtitle.trimmed();
    clip.position = clip.templateKind == AnimationTemplate::headline
                        ? CompositionPoint{0.5, 0.20}
                        : (clip.templateKind == AnimationTemplate::calloutBadge
                               ? CompositionPoint{0.78, 0.16}
                               : CompositionPoint{0.5, 0.82});
    try {
        auto tl = m_store->project().timeline;
        qint64 highest = 0;
        for (const auto &c : tl.animationClips)
            highest = std::max(highest, c.layerIndex + 1);
        clip.layerIndex = highest;
        tl.animationClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加动效卡片"));
        setTrackVisible(QStringLiteral("overlays"), true);
        m_store->setSelection(EditorSelection{EditorSelection::Kind::animation, clip.id});
        emit timelineChanged();
        emit selectionOrTimeChanged();
        return clip.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

QString EditorTimelineController::addScreenEffectClipAtPlayhead() {
    if (!m_store)
        return {};
    const double dur = duration();
    const double start =
        m_playback ? std::clamp(m_playback->outputTime(), 0.0, std::max(dur - 0.25, 0.0)) : 0.0;
    const double clipDur = dur > 0.25 ? std::clamp(2.5, 0.25, std::max(dur - start, 0.25)) : 2.5;
    ScreenEffectClip clip;
    clip.startTime = start;
    clip.duration = clipDur;
    clip.lens = m_store->project().canvas.lens;
    if (!clip.lens.hasScreenEffects())
        clip.lens.vignette = 0.35;
    clip.components = LensComponents::appearance;
    try {
        auto tl = m_store->project().timeline;
        tl.screenEffectClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("添加画面特效选区"));
        setTrackVisible(QStringLiteral("overlays"), true);
        emit timelineChanged();
        emit selectionOrTimeChanged();
        return clip.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

void EditorTimelineController::removeScreenEffectClipById(const QString &id) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        tl.screenEffectClips.removeIf([&](const ScreenEffectClip &c) { return c.id == id; });
        m_store->replaceTimeline(tl, QStringLiteral("删除画面特效选区"));
        emit timelineChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::selectAudioClip(const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    const EditorSelection sel{EditorSelection::Kind::audioClip, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

void EditorTimelineController::selectSubtitle(const QString &id) {
    if (!m_store) return;
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    const EditorSelection sel{EditorSelection::Kind::subtitle, id};
    m_store->setSelection(sel);
    revealSelectionIfNeeded(sel);
}

static std::optional<EditorSelection::Kind> selectionKindFromKey(const QString &kind) {
    using K = EditorSelection::Kind;
    if (kind == QLatin1String("primary") || kind == QLatin1String("primarySegment"))
        return K::primarySegment;
    if (kind == QLatin1String("zoom")) return K::zoom;
    if (kind == QLatin1String("screenMotion")) return K::screenMotion;
    if (kind == QLatin1String("cameraMotion")) return K::cameraMotion;
    if (kind == QLatin1String("mosaic")) return K::mosaic;
    if (kind == QLatin1String("sticker")) return K::sticker;
    if (kind == QLatin1String("video") || kind == QLatin1String("videoClip")) return K::videoClip;
    if (kind == QLatin1String("audio") || kind == QLatin1String("audioClip")) return K::audioClip;
    if (kind == QLatin1String("subtitle")) return K::subtitle;
    if (kind == QLatin1String("animation")) return K::animation;
    return std::nullopt;
}

void EditorTimelineController::toggleClipMultiSelection(const QString &kind, const QString &id) {
    if (!m_store || id.isEmpty())
        return;
    const auto parsed = selectionKindFromKey(kind);
    if (!parsed)
        return;
    // Promote current single selection into multi-selection when starting a group.
    if (m_multiSelection.isEmpty() && m_store->selection()) {
        const auto cur = *m_store->selection();
        if (cur.kind == EditorSelection::Kind::primarySegment) {
            if (!cur.id.isEmpty())
                m_selectedPrimaryIds.insert(cur.id);
        } else if (!cur.id.isEmpty() && cur.kind != EditorSelection::Kind::canvas &&
                   cur.kind != EditorSelection::Kind::screen) {
            m_multiSelection.push_back(cur);
        }
    }
    if (*parsed == EditorSelection::Kind::primarySegment) {
        if (m_selectedPrimaryIds.contains(id))
            m_selectedPrimaryIds.remove(id);
        else
            m_selectedPrimaryIds.insert(id);
    } else {
        const EditorSelection target{*parsed, id};
        const int idx = m_multiSelection.indexOf(target);
        if (idx >= 0)
            m_multiSelection.removeAt(idx);
        else
            m_multiSelection.push_back(target);
    }
    if (!m_multiSelection.isEmpty())
        m_store->setSelection(m_multiSelection.last());
    else if (!m_selectedPrimaryIds.isEmpty())
        m_store->setSelection(
            EditorSelection{EditorSelection::Kind::primarySegment, *m_selectedPrimaryIds.cbegin()});
    else
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::applyMarqueeSelection(const QVariantList &items, bool additive) {
    if (!m_store)
        return;
    if (!additive) {
        m_multiSelection.clear();
        m_selectedPrimaryIds.clear();
    } else if (m_multiSelection.isEmpty() && m_store->selection()) {
        const auto cur = *m_store->selection();
        if (cur.kind == EditorSelection::Kind::primarySegment && !cur.id.isEmpty())
            m_selectedPrimaryIds.insert(cur.id);
        else if (!cur.id.isEmpty() && cur.kind != EditorSelection::Kind::canvas &&
                 cur.kind != EditorSelection::Kind::screen)
            m_multiSelection.push_back(cur);
    }
    for (const auto &v : items) {
        const auto m = v.toMap();
        const auto k = selectionKindFromKey(m.value(QStringLiteral("kind")).toString());
        const QString id = m.value(QStringLiteral("id")).toString();
        if (!k || id.isEmpty())
            continue;
        if (*k == EditorSelection::Kind::primarySegment) {
            m_selectedPrimaryIds.insert(id);
        } else {
            const EditorSelection sel{*k, id};
            if (!m_multiSelection.contains(sel))
                m_multiSelection.push_back(sel);
        }
    }
    if (!m_selectedPrimaryIds.isEmpty()) {
        QString firstId = *m_selectedPrimaryIds.cbegin();
        if (const auto map = currentTimelineMap()) {
            for (const auto &seg : map->segments()) {
                if (m_selectedPrimaryIds.contains(seg.id)) {
                    firstId = seg.id;
                    break;
                }
            }
        }
        m_store->setSelection(EditorSelection{EditorSelection::Kind::primarySegment, firstId});
    } else if (!m_multiSelection.isEmpty()) {
        m_store->setSelection(m_multiSelection.first());
    } else {
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    }
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::clearMultiSelection() {
    if (m_multiSelection.isEmpty() && m_selectedPrimaryIds.size() <= 1)
        return;
    m_multiSelection.clear();
    if (m_store && m_store->selection() &&
        m_store->selection()->kind == EditorSelection::Kind::primarySegment)
        m_selectedPrimaryIds = {m_store->selection()->id};
    else
        m_selectedPrimaryIds.clear();
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::clearSelection() {
    m_multiSelection.clear();
    m_selectedPrimaryIds.clear();
    if (m_store)
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    emit timelineChanged();
    emit selectionOrTimeChanged();
}

void EditorTimelineController::splitPrimaryAt(double outputTime) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const QString newRightId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        const auto next = splitPrimarySegment(m_store->project().timeline, outputTime, newRightId,
                                              fullSourceDuration());
        m_store->replaceTimeline(next, QStringLiteral("分割主片段"));
        selectPrimarySegment(newRightId);
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

bool EditorTimelineController::canFreeze() const {
    if (!m_store || !m_playback)
        return false;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    if (sel && sel->kind == EditorSelection::Kind::videoClip) {
        for (const auto &v : m_store->previewProject().timeline.videoClips) {
            if (v.id == sel->id)
                return t >= v.timing.startTime - 0.002 && t <= v.timing.endTime() + 0.002;
        }
    }
    if (const auto map = currentTimelineMap()) {
        if (map->segmentAt(t).has_value())
            return true;
        if (!map->segments().isEmpty() && std::abs(t - map->duration()) <= 0.002)
            return true;
    }
    return false;
}

void EditorTimelineController::freezeAtPlayhead(double durationSeconds) {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    if (sel && sel->kind == EditorSelection::Kind::videoClip) {
        freezeVideoOverlayAtPlayhead(sel->id, durationSeconds);
        return;
    }
    if (const auto map = currentTimelineMap()) {
        if (const auto seg = map->segmentAt(t)) {
            freezePrimarySegmentAtPlayhead(seg->id, durationSeconds);
            return;
        }
        if (!map->segments().isEmpty() && std::abs(t - map->duration()) <= 0.002) {
            freezePrimarySegmentAtPlayhead(map->segments().back().id, durationSeconds);
            return;
        }
    }
}

void EditorTimelineController::freezePrimarySegmentAtPlayhead(const QString &segmentId,
                                                              double durationSeconds) {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const double fullSrc = fullSourceDuration();
    if (fullSrc <= 0.0)
        return;
    const double dur = std::clamp(std::isfinite(durationSeconds) ? durationSeconds : 2.0, 0.2, 30.0);
    const QString freezeId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    const QString rightId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    try {
        const auto updated = freezePrimarySegment(m_store->project().timeline, segmentId, t, dur,
                                                  freezeId, rightId, fullSrc);
        m_store->replaceTimeline(updated, QStringLiteral("插入定格帧"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::primarySegment, freezeId});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::freezeVideoOverlayAtPlayhead(const QString &clipId,
                                                            double durationSeconds) {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const double dur = std::clamp(std::isfinite(durationSeconds) ? durationSeconds : 2.0, 0.2, 30.0);
    const QString freezeId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    const QString rightId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    try {
        const auto updated = freezeVideoOverlay(m_store->project().timeline, clipId, t, dur,
                                                freezeId, rightId);
        m_store->replaceTimeline(updated, QStringLiteral("插入画中画定格帧"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::videoClip, freezeId});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::splitAtPlayhead() {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    try {
        if (sel && sel->kind == EditorSelection::Kind::zoom) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.zoomClips.size(); ++i) {
                if (tl.zoomClips[i].id == sel->id) {
                    const auto split = EditorTimelineMath::splitZoomClip(tl.zoomClips[i], t);
                    if (!split) return;
                    tl.zoomClips[i] = split->first;
                    tl.zoomClips.insert(i + 1, split->second);
                    m_store->replaceTimeline(tl, QStringLiteral("分割缩放动画"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::zoom, split->second.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::screenMotion) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.screenMotionClips.size(); ++i) {
                if (tl.screenMotionClips[i].id == sel->id) {
                    const auto split =
                        EditorTimelineMath::splitMotionTiming(tl.screenMotionClips[i].timing, t);
                    if (!split) return;
                    ScreenMotionClip right = tl.screenMotionClips[i];
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.screenMotionClips[i].timing = split->first;
                    right.timing = split->second;
                    tl.screenMotionClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割屏幕 3D"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::screenMotion, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::cameraMotion) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.cameraMotionClips.size(); ++i) {
                if (tl.cameraMotionClips[i].id == sel->id) {
                    const auto split =
                        EditorTimelineMath::splitMotionTiming(tl.cameraMotionClips[i].timing, t);
                    if (!split) return;
                    CameraMotionClip right = tl.cameraMotionClips[i];
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.cameraMotionClips[i].timing = split->first;
                    right.timing = split->second;
                    tl.cameraMotionClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割摄像运动"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::cameraMotion, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::mosaic) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.mosaicClips.size(); ++i) {
                if (tl.mosaicClips[i].id == sel->id) {
                    const auto &c = tl.mosaicClips[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    MosaicClip right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.mosaicClips[i].timing.duration = t - c.timing.startTime;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    tl.mosaicClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割叠加内容"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::mosaic, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::sticker) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.stickerClips.size(); ++i) {
                if (tl.stickerClips[i].id == sel->id) {
                    const auto &c = tl.stickerClips[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    StickerClip right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.stickerClips[i].timing.duration = t - c.timing.startTime;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    tl.stickerClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割贴图"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::sticker, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::videoClip) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.videoClips.size(); ++i) {
                if (tl.videoClips[i].id == sel->id) {
                    const auto &c = tl.videoClips[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    const double elapsed = t - c.timing.startTime;
                    VideoClip right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.videoClips[i].timing.duration = elapsed;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    right.sourceStart = c.sourceStart + elapsed * c.playbackRate;
                    tl.videoClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割画中画视频"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::videoClip, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::audioClip) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.audioClips.size(); ++i) {
                if (tl.audioClips[i].id == sel->id) {
                    const auto &c = tl.audioClips[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    const double elapsed = t - c.timing.startTime;
                    AudioClip right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.audioClips[i].timing.duration = elapsed;
                    tl.audioClips[i].fadeOut = 0;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    right.sourceStart = c.sourceStart + elapsed * c.playbackRate;
                    right.fadeIn = 0;
                    tl.audioClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割音频片段"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::audioClip, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::subtitle) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.subtitleCues.size(); ++i) {
                if (tl.subtitleCues[i].id == sel->id) {
                    const auto &c = tl.subtitleCues[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    SubtitleCue right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.subtitleCues[i].timing.duration = t - c.timing.startTime;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    tl.subtitleCues.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割字幕"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::subtitle, right.id});
                    return;
                }
            }
            return;
        }
        if (sel && sel->kind == EditorSelection::Kind::animation) {
            auto tl = m_store->project().timeline;
            for (int i = 0; i < tl.animationClips.size(); ++i) {
                if (tl.animationClips[i].id == sel->id) {
                    const auto &c = tl.animationClips[i];
                    if (t <= c.timing.startTime + 0.01 || t >= c.timing.endTime() - 0.01) return;
                    AnimationClip right = c;
                    right.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
                    tl.animationClips[i].timing.duration = t - c.timing.startTime;
                    right.timing.startTime = t;
                    right.timing.duration = c.timing.endTime() - t;
                    tl.animationClips.insert(i + 1, right);
                    m_store->replaceTimeline(tl, QStringLiteral("分割动效卡片"));
                    m_store->setSelection(EditorSelection{EditorSelection::Kind::animation, right.id});
                    return;
                }
            }
            return;
        }
        splitPrimaryAt(t);
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::rippleTrimBeforePlayhead() {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    try {
        if (sel && sel->kind == EditorSelection::Kind::zoom) {
            const auto &clips = m_store->project().timeline.zoomClips;
            for (const auto &c : clips) {
                if (c.id == sel->id && t > c.startTime + 0.01 && t < c.endTime - 0.01) {
                    const auto resized = EditorTimelineMath::resizingZoomClip(
                        c, true, t, clips, duration(),
                        m_store->project().motion.defaultZoomTransitionDuration);
                    if (const auto cmd = ProjectCommand::replacingZoom(m_store->project(), c.id, resized))
                        m_store->perform(*cmd, QStringLiteral("Q 修剪缩放开始"));
                    m_playback->seek(resized.startTime, true);
                    return;
                }
            }
            return;
        }
        if (sel && (sel->kind == EditorSelection::Kind::screenMotion ||
                    sel->kind == EditorSelection::Kind::cameraMotion)) {
            const bool isCam = sel->kind == EditorSelection::Kind::cameraMotion;
            auto tl = m_store->project().timeline;
            if (isCam) {
                for (auto &c : tl.cameraMotionClips) {
                    if (c.id == sel->id && t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01) {
                        const auto b = motionBoundsFor(c.id, tl.cameraMotionClips, duration());
                        c.timing = EditorTimelineMath::adjustedMotionTiming(
                            c.timing, TimelineEdgeMode::leading, t - c.timing.startTime, b, duration());
                        m_store->replaceTimeline(tl, QStringLiteral("Q 修剪摄像运动开始"));
                        return;
                    }
                }
            } else {
                for (auto &c : tl.screenMotionClips) {
                    if (c.id == sel->id && t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01) {
                        const auto b = motionBoundsFor(c.id, tl.screenMotionClips, duration());
                        c.timing = EditorTimelineMath::adjustedMotionTiming(
                            c.timing, TimelineEdgeMode::leading, t - c.timing.startTime, b, duration());
                        m_store->replaceTimeline(tl, QStringLiteral("Q 修剪屏幕 3D 开始"));
                        return;
                    }
                }
            }
            return;
        }
        if (const auto map = currentTimelineMap()) {
            for (const auto &seg : map->segments()) {
                if (t > seg.outputStart + 0.01 && seg.outputEnd() - t >= kMinimumPrimaryDuration) {
                    const auto next = trimPrimarySegment(
                        m_store->project().timeline, seg.id, RecordingSegmentTrimEdge::left, t,
                        fullSourceDuration(),
                        m_store->project().motion.defaultZoomTransitionDuration);
                    m_store->replaceTimeline(next, QStringLiteral("Q 波纹删除"));
                    selectPrimarySegment(seg.id);
                    m_playback->seek(seg.outputStart, true);
                    return;
                }
            }
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::rippleTrimAfterPlayhead() {
    if (!m_store || !m_playback)
        return;
    const double t = m_playback->outputTime();
    const auto sel = m_store->selection();
    try {
        if (sel && sel->kind == EditorSelection::Kind::zoom) {
            const auto &clips = m_store->project().timeline.zoomClips;
            for (const auto &c : clips) {
                if (c.id == sel->id && t > c.startTime + 0.01 && t < c.endTime - 0.01) {
                    const auto resized = EditorTimelineMath::resizingZoomClip(
                        c, false, t, clips, duration(),
                        m_store->project().motion.defaultZoomTransitionDuration);
                    if (const auto cmd = ProjectCommand::replacingZoom(m_store->project(), c.id, resized))
                        m_store->perform(*cmd, QStringLiteral("W 修剪缩放结束"));
                    m_playback->seek(resized.endTime, true);
                    return;
                }
            }
            return;
        }
        if (sel && (sel->kind == EditorSelection::Kind::screenMotion ||
                    sel->kind == EditorSelection::Kind::cameraMotion)) {
            const bool isCam = sel->kind == EditorSelection::Kind::cameraMotion;
            auto tl = m_store->project().timeline;
            if (isCam) {
                for (auto &c : tl.cameraMotionClips) {
                    if (c.id == sel->id && t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01) {
                        const auto b = motionBoundsFor(c.id, tl.cameraMotionClips, duration());
                        c.timing = EditorTimelineMath::adjustedMotionTiming(
                            c.timing, TimelineEdgeMode::trailing, t - c.timing.endTime(), b, duration());
                        m_store->replaceTimeline(tl, QStringLiteral("W 修剪摄像运动结束"));
                        return;
                    }
                }
            } else {
                for (auto &c : tl.screenMotionClips) {
                    if (c.id == sel->id && t > c.timing.startTime + 0.01 && t < c.timing.endTime() - 0.01) {
                        const auto b = motionBoundsFor(c.id, tl.screenMotionClips, duration());
                        c.timing = EditorTimelineMath::adjustedMotionTiming(
                            c.timing, TimelineEdgeMode::trailing, t - c.timing.endTime(), b, duration());
                        m_store->replaceTimeline(tl, QStringLiteral("W 修剪屏幕 3D 结束"));
                        return;
                    }
                }
            }
            return;
        }
        if (const auto map = currentTimelineMap()) {
            for (const auto &seg : map->segments()) {
                if (t - seg.outputStart >= kMinimumPrimaryDuration && seg.outputEnd() - t > 0.01) {
                    const auto next = trimPrimarySegment(
                        m_store->project().timeline, seg.id, RecordingSegmentTrimEdge::right, t,
                        fullSourceDuration(),
                        m_store->project().motion.defaultZoomTransitionDuration);
                    m_store->replaceTimeline(next, QStringLiteral("W 波纹删除"));
                    selectPrimarySegment(seg.id);
                    m_playback->seek(t, true);
                    return;
                }
            }
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

bool EditorTimelineController::deleteSelection() {
    if (!m_store)
        return false;
    using K = EditorSelection::Kind;
    if (hasMultiSelection()) {
        try {
            auto tl = m_store->project().timeline;
            const double defaultTrans = m_store->project().motion.defaultZoomTransitionDuration;
            for (const auto &item : m_multiSelection) {
                switch (item.kind) {
                case K::zoom:
                    tl.zoomClips.removeIf([&](const ZoomClip &c) { return c.id == item.id; });
                    break;
                case K::screenMotion:
                    tl = removingScreenMotion(tl, item.id, defaultTrans);
                    break;
                case K::cameraMotion:
                    tl = removingCameraMotion(tl, item.id, defaultTrans);
                    break;
                case K::mosaic:
                    tl.mosaicClips.removeIf([&](const MosaicClip &c) { return c.id == item.id; });
                    break;
                case K::sticker:
                    tl.stickerClips.removeIf([&](const StickerClip &c) { return c.id == item.id; });
                    break;
                case K::videoClip:
                    tl.videoClips.removeIf([&](const VideoClip &c) { return c.id == item.id; });
                    break;
                case K::audioClip:
                    tl.audioClips.removeIf([&](const AudioClip &c) { return c.id == item.id; });
                    break;
                case K::subtitle:
                    tl.subtitleCues.removeIf([&](const SubtitleCue &c) { return c.id == item.id; });
                    break;
                case K::animation:
                    tl.animationClips.removeIf([&](const AnimationClip &c) { return c.id == item.id; });
                    break;
                default:
                    break;
                }
            }
            if (!m_selectedPrimaryIds.isEmpty() && fullSourceDuration() > 0.0) {
                if (const auto map = currentTimelineMap()) {
                    QStringList removable;
                    for (const auto &seg : map->segments())
                        if (m_selectedPrimaryIds.contains(seg.id))
                            removable.push_back(seg.id);
                    const int maxRemove = std::max(int(map->segments().size()) - 1, 0);
                    for (int i = 0; i < std::min(int(removable.size()), maxRemove); ++i) {
                        tl = removePrimarySegment(tl, removable[i], fullSourceDuration(),
                                                  defaultTrans);
                    }
                }
            }
            m_store->replaceTimeline(tl, QStringLiteral("删除所选"));
            clearSelection();
            return true;
        } catch (const std::exception &e) {
            emit errorOccurred(QString::fromUtf8(e.what()));
            return false;
        }
    }
    if (!m_store->selection())
        return false;
    const auto sel = *m_store->selection();
    switch (sel.kind) {
    case K::primarySegment: removePrimarySegmentById(sel.id); return true;
    case K::zoom: removeZoomById(sel.id); return true;
    case K::screenMotion: removeMotionById(QStringLiteral("screen"), sel.id); return true;
    case K::cameraMotion: removeMotionById(QStringLiteral("camera"), sel.id); return true;
    case K::mosaic: removeOverlayById(QStringLiteral("mosaic"), sel.id); return true;
    case K::sticker: removeOverlayById(QStringLiteral("sticker"), sel.id); return true;
    case K::videoClip: removeOverlayById(QStringLiteral("video"), sel.id); return true;
    case K::animation: removeOverlayById(QStringLiteral("animation"), sel.id); return true;
    case K::audioClip: removeAudioClipById(sel.id); return true;
    case K::subtitle: removeSubtitleById(sel.id); return true;
    default: return false;
    }
}

void EditorTimelineController::trimPrimaryEdge(const QString &segmentId, const QString &edge,
                                               double newOutputTime) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const auto which = edge == QLatin1String("left") ? RecordingSegmentTrimEdge::left
                                                         : RecordingSegmentTrimEdge::right;
        const auto next = trimPrimarySegment(
            m_store->project().timeline, segmentId, which, newOutputTime, fullSourceDuration(),
            m_store->project().motion.defaultZoomTransitionDuration);
        m_store->replaceTimeline(next, QStringLiteral("裁剪主片段"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removePrimarySegmentById(const QString &segmentId) {
    if (!m_store || fullSourceDuration() <= 0.0 || isTrackLocked(QStringLiteral("primary")))
        return;
    try {
        const auto next = removePrimarySegment(
            m_store->project().timeline, segmentId, fullSourceDuration(),
            m_store->project().motion.defaultZoomTransitionDuration);
        m_store->replaceTimeline(next, QStringLiteral("删除主片段"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

int EditorTimelineController::computePrimaryReorderTargetIndex(
    const QVector<ResolvedSegment> &segments, const QString &segmentId,
    double translationSeconds) {
    if (!std::isfinite(translationSeconds) || segments.size() <= 1)
        return 0;
    int originalSlot = -1;
    ResolvedSegment moving;
    QVector<ResolvedSegment> others;
    others.reserve(segments.size());
    for (int i = 0; i < segments.size(); ++i) {
        if (segments[i].id == segmentId) {
            originalSlot = i;
            moving = segments[i];
        } else {
            others.push_back(segments[i]);
        }
    }
    if (originalSlot < 0)
        return 0;
    // Match upstream d9d9bdd5: use leading edge when dragging left and trailing
    // edge when dragging right against fixed pre-drag midpoints so long clips
    // crossing short clips swap cleanly without oscillation.
    if (translationSeconds < 0.0) {
        const double leadingEdge = moving.outputStart + translationSeconds;
        int next = 0;
        for (int i = 0; i < std::min(originalSlot, int(others.size())); ++i) {
            const double mid = others[i].outputStart + others[i].outputDuration() * 0.5;
            if (mid < leadingEdge)
                ++next;
        }
        return next;
    }
    if (translationSeconds > 0.0) {
        const double trailingEdge = moving.outputEnd() + translationSeconds;
        int passedRight = 0;
        for (int i = originalSlot; i < others.size(); ++i) {
            const double mid = others[i].outputStart + others[i].outputDuration() * 0.5;
            if (mid < trailingEdge)
                ++passedRight;
        }
        return originalSlot + passedRight;
    }
    return originalSlot;
}

int EditorTimelineController::previewPrimaryReorderIndex(const QString &segmentId,
                                                         double translationSeconds) const {
    if (!m_store || fullSourceDuration() <= 0.0)
        return 0;
    const TimelineMap map(fullSourceDuration(),
                          m_store->project().timeline.sourceSequence.segments);
    return computePrimaryReorderTargetIndex(map.segments(), segmentId, translationSeconds);
}

void EditorTimelineController::reorderPrimarySegment(const QString &segmentId, int targetIndex) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const auto next = movePrimarySegment(m_store->project().timeline, segmentId, targetIndex,
                                             fullSourceDuration());
        m_store->replaceTimeline(next, QStringLiteral("重排主片段"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::setPrimarySegmentRate(const QString &segmentId, double rate) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const auto next = settingPlaybackRate(m_store->project().timeline, segmentId, rate,
                                              fullSourceDuration());
        m_store->replaceTimeline(next, QStringLiteral("调整片段倍速"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::mergeAdjacentSegments(const QString &previousId,
                                                     const QString &nextId) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const auto next = mergeAdjacentPrimarySegments(m_store->project().timeline, previousId,
                                                       nextId, fullSourceDuration());
        m_store->replaceTimeline(next, QStringLiteral("合并主片段"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::restoreCutGap(const QString &previousId, const QString &nextId) {
    if (!m_store || fullSourceDuration() <= 0.0)
        return;
    try {
        const QString restoredId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        const auto next = restorePrimaryGap(m_store->project().timeline, previousId, nextId,
                                            restoredId, fullSourceDuration());
        m_store->replaceTimeline(next, QStringLiteral("还原已删片段"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

// MARK: - Zoom / Motion / Overlay Dragging & Creation

QVector<double> EditorTimelineController::magneticTargets(const QString &excludedId) const {
    QVector<double> pts;
    const double dur = duration();
    if (dur <= 0.0 || !m_store)
        return pts;
    pts.push_back(0.0);
    pts.push_back(dur);
    if (const auto map = currentTimelineMap()) {
        for (const auto &seg : map->segments()) {
            if (seg.id == excludedId) continue;
            pts.push_back(seg.outputStart);
            pts.push_back(seg.outputEnd());
        }
    }
    const auto &tl = m_store->project().timeline;
    if (showsZoomTrack())
        for (const auto &c : tl.zoomClips)
            if (c.id != excludedId) { pts.push_back(c.startTime); pts.push_back(c.endTime); }
    if (showsScreenMotionTrack())
        for (const auto &c : tl.screenMotionClips)
            if (c.id != excludedId) { pts.push_back(c.timing.startTime); pts.push_back(c.timing.endTime()); }
    if (showsCameraMotionTrack())
        for (const auto &c : tl.cameraMotionClips)
            if (c.id != excludedId) { pts.push_back(c.timing.startTime); pts.push_back(c.timing.endTime()); }
    if (showsOverlayTrack()) {
        for (const auto &c : tl.mosaicClips)
            if (c.id != excludedId) { pts.push_back(c.timing.startTime); pts.push_back(c.timing.endTime()); }
        for (const auto &c : tl.stickerClips)
            if (c.id != excludedId) { pts.push_back(c.timing.startTime); pts.push_back(c.timing.endTime()); }
        for (const auto &c : tl.animationClips)
            if (c.id != excludedId) { pts.push_back(c.timing.startTime); pts.push_back(c.timing.endTime()); }
    }
    if (const auto map = currentTimelineMap()) {
        const double totalDur = map->duration();
        for (const auto &m : m_store->project().recordingMarkers) {
            if (m.id == excludedId)
                continue;
            const auto out = map->outputTime(m.sourceTime);
            if (!out)
                continue;
            const double startOut = std::clamp(*out, 0.0, totalDur);
            pts.push_back(startOut);
            if (m.isRange()) {
                const double endOut = std::clamp(startOut + m.duration, 0.0, totalDur);
                if (endOut > startOut + 1e-4)
                    pts.push_back(endOut);
            }
        }
    }
    if (m_playback)
        pts.push_back(m_playback->outputTime());
    return pts;
}

void EditorTimelineController::createZoomRange(double startTime, double endTime) {
    if (!m_store || duration() <= 0.0)
        return;
    const double scale = m_store->project().motion.defaultZoomScale.value_or(
        m_preferences ? m_preferences->rememberedZoomCreationScale() : 1.6);
    const double trans = m_store->project().motion.defaultZoomTransitionDuration;
    auto clip = EditorTimelineMath::fitZoomClip(
        startTime, endTime, m_store->project().timeline.zoomClips, duration(), scale, {0.5, 0.5},
        ZoomOrigin::manual, m_store->project().motion.defaultZoomEasing, trans);
    if (!clip) {
        emit errorOccurred(QStringLiteral("当前位置没有足够的空闲时间来添加缩放动画。"));
        return;
    }
    if (m_preferences) {
        if (const auto rememberedFocus = m_preferences->rememberedShotFocusEffect())
            clip->focusEffect = *rememberedFocus;
        if (const auto rememberedVig = m_preferences->rememberedShotVignette()) {
            RecordingLens lens = clip->lens.value_or(RecordingLens{});
            lens.vignette = *rememberedVig;
            clip->lens = lens;
            clip->lensComponents |= LensComponents::vignette;
        }
    }
    try {
        m_store->perform(ProjectCommand::insertingZoom(m_store->project(), *clip),
                         QStringLiteral("添加缩放动画"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::zoom, clip->id});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::beginZoomDrag(const QString &id, const QString &mode) {
    cancelActiveGesture();
    if (!m_store || isTrackLocked(QStringLiteral("zoom")))
        return;
    for (const auto &c : m_store->project().timeline.zoomClips) {
        if (c.id == id) {
            if (m_playback) m_playback->pause(false);
            m_zoomDrag = ZoomDragState{c, edgeModeFromString(mode)};
            m_store->beginInteraction(EditorTool::editZoom,
                                      EditorSelection{EditorSelection::Kind::zoom, id});
            return;
        }
    }
}

void EditorTimelineController::updateZoomDrag(double deltaSeconds, double documentWidth,
                                              bool shiftHeld) {
    if (!m_store || !m_zoomDrag || duration() <= 0.0)
        return;
    const auto &origin = m_zoomDrag->origin;
    double delta = deltaSeconds;
    if (snappingEnabled() && documentWidth > 0.0) {
        const QVector<double> offsets =
            m_zoomDrag->mode == TimelineEdgeMode::move     ? QVector<double>{0.0, origin.duration()}
            : m_zoomDrag->mode == TimelineEdgeMode::leading ? QVector<double>{0.0}
                                                           : QVector<double>{origin.duration()};
        const double snapped = m_snap.resolve(
            origin.startTime + deltaSeconds, offsets, {origin.startTime, origin.endTime},
            documentWidth / std::max(duration(), 0.001), shiftHeld,
            [&] { return magneticTargets(origin.id); });
        delta = snapped - origin.startTime;
    }
    const double defExit = m_store->project().motion.defaultZoomTransitionDuration;
    ZoomClip next = origin;
    if (m_zoomDrag->mode == TimelineEdgeMode::move)
        next = EditorTimelineMath::movingZoomClip(
            origin, origin.startTime + delta, m_store->previewProject().timeline.zoomClips,
            duration(), defExit);
    else if (m_zoomDrag->mode == TimelineEdgeMode::leading)
        next = EditorTimelineMath::resizingZoomClip(
            origin, true, origin.startTime + delta, m_store->previewProject().timeline.zoomClips,
            duration(), defExit);
    else
        next = EditorTimelineMath::resizingZoomClip(
            origin, false, origin.endTime + delta, m_store->previewProject().timeline.zoomClips,
            duration(), defExit);

    m_snap.validate(m_zoomDrag->mode == TimelineEdgeMode::move
                        ? QVector<double>{next.startTime, next.endTime}
                        : QVector<double>{m_zoomDrag->mode == TimelineEdgeMode::leading
                                              ? next.startTime
                                              : next.endTime});
    emit snapChanged();
    m_store->updateInteraction([next, defExit](RecorderProject &p) {
        for (auto &c : p.timeline.zoomClips)
            if (c.id == next.id) { c = next; break; }
        for (const auto &patch : EditorTimelineMath::exitNormalizations(next.id, p.timeline.zoomClips, defExit))
            for (auto &c : p.timeline.zoomClips)
                if (c.id == patch.id) { c = patch; break; }
        EditorTimelineMath::normalizeZoomOrder(p.timeline.zoomClips);
    });
}

void EditorTimelineController::endZoomDrag(bool commit) {
    if (!m_zoomDrag)
        return;
    m_zoomDrag.reset();
    m_snap.reset();
    emit snapChanged();
    if (!m_store)
        return;
    if (!commit) {
        m_store->cancelInteraction();
        return;
    }
    try {
        m_store->commitInteraction(QStringLiteral("调整缩放"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removeZoomById(const QString &id) {
    if (!m_store)
        return;
    try {
        m_store->perform(ProjectCommand::removingZoom(m_store->project(), id),
                         QStringLiteral("删除缩放动画"));
        if (m_store->selection() && m_store->selection()->kind == EditorSelection::Kind::zoom &&
            m_store->selection()->id == id)
            m_store->setSelection(EditorSelection{EditorSelection::Kind::zoomTrack});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::createMotionRange(const QString &track, double startTime,
                                                 double endTime) {
    if (!m_store || duration() <= 0.0)
        return;
    const double s = std::clamp(std::min(startTime, endTime), 0.0, duration());
    const double e = std::clamp(
        std::abs(endTime - startTime) < kMinimumEffectDuration ? s + 1.5 : std::max(startTime, endTime),
        s + kMinimumEffectDuration, duration());
    if (e - s < kMinimumEffectDuration)
        return;
    try {
        if (track == QLatin1String("camera")) {
            CameraMotionClip clip;
            clip.timing.startTime = s;
            clip.timing.duration = e - s;
            clip.timing.returnDuration = std::min(0.7, std::max(duration() - e, 0.0));
            const auto next = insertingCameraMotion(m_store->project().timeline, clip);
            m_store->replaceTimeline(next, QStringLiteral("添加摄像运动"));
            m_store->setSelection(EditorSelection{EditorSelection::Kind::cameraMotion, clip.id});
        } else {
            TransitionTiming timing;
            timing.startTime = s;
            timing.duration = e - s;
            timing.returnDuration = std::min(0.7, std::max(duration() - e, 0.0));
            ScreenMotionClip clip;
            if (const auto &rawDefault = m_store->project().motion.defaultScreenMotion) {
                if (const auto style = ScreenMotionCreationStyle::decode(*rawDefault))
                    clip = style->makeClip(timing);
                else
                    clip.timing = timing;
            } else {
                clip.timing = timing;
            }
            if (m_preferences) {
                if (!clip.focusEffect) {
                    if (const auto rememberedFocus = m_preferences->rememberedShotFocusEffect())
                        clip.focusEffect = *rememberedFocus;
                }
                if (const auto rememberedVig = m_preferences->rememberedShotVignette()) {
                    RecordingLens lens = clip.lens.value_or(RecordingLens{});
                    lens.vignette = *rememberedVig;
                    clip.lens = lens;
                    clip.lensComponents |= LensComponents::vignette;
                }
            }
            const auto next = insertingScreenMotion(m_store->project().timeline, clip);
            m_store->replaceTimeline(next, QStringLiteral("添加屏幕 3D"));
            m_store->setSelection(EditorSelection{EditorSelection::Kind::screenMotion, clip.id});
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::beginMotionDrag(const QString &track, const QString &id,
                                               const QString &mode) {
    cancelActiveGesture();
    if (!m_store)
        return;
    const bool isCam = track == QLatin1String("camera");
    if (isCam) {
        const auto &clips = m_store->project().timeline.cameraMotionClips;
        for (const auto &c : clips) {
            if (c.id == id) {
                if (m_playback) m_playback->pause(false);
                m_motionDrag = MotionDragState{true, id, c.timing,
                                               motionBoundsFor(id, clips, duration()),
                                               edgeModeFromString(mode)};
                m_store->beginInteraction(EditorTool::editCameraMotion,
                                          EditorSelection{EditorSelection::Kind::cameraMotion, id});
                return;
            }
        }
    } else {
        const auto &clips = m_store->project().timeline.screenMotionClips;
        for (const auto &c : clips) {
            if (c.id == id) {
                if (m_playback) m_playback->pause(false);
                m_motionDrag = MotionDragState{false, id, c.timing,
                                               motionBoundsFor(id, clips, duration()),
                                               edgeModeFromString(mode)};
                m_store->beginInteraction(EditorTool::editScreenMotion,
                                          EditorSelection{EditorSelection::Kind::screenMotion, id});
                return;
            }
        }
    }
}

void EditorTimelineController::updateMotionDrag(double deltaSeconds, double documentWidth,
                                                bool shiftHeld) {
    if (!m_store || !m_motionDrag || duration() <= 0.0)
        return;
    const auto &orig = m_motionDrag->origin;
    double delta = deltaSeconds;
    if (snappingEnabled() && documentWidth > 0.0) {
        const QVector<double> offsets =
            m_motionDrag->mode == TimelineEdgeMode::move     ? QVector<double>{0.0, orig.duration}
            : m_motionDrag->mode == TimelineEdgeMode::leading ? QVector<double>{0.0}
                                                             : QVector<double>{orig.duration};
        const double snapped = m_snap.resolve(
            orig.startTime + deltaSeconds, offsets, {orig.startTime, orig.endTime()},
            documentWidth / std::max(duration(), 0.001), shiftHeld,
            [&] { return magneticTargets(m_motionDrag->id); });
        delta = snapped - orig.startTime;
    }
    const auto adjusted = EditorTimelineMath::adjustedMotionTiming(
        orig, m_motionDrag->mode, delta, m_motionDrag->bounds, duration());
    m_snap.validate(m_motionDrag->mode == TimelineEdgeMode::move
                        ? QVector<double>{adjusted.startTime, adjusted.endTime()}
                        : QVector<double>{m_motionDrag->mode == TimelineEdgeMode::leading
                                              ? adjusted.startTime
                                              : adjusted.endTime()});
    emit snapChanged();
    const bool isCam = m_motionDrag->isCamera;
    const QString id = m_motionDrag->id;
    m_store->updateInteraction([isCam, id, adjusted](RecorderProject &p) {
        if (isCam) {
            for (auto &c : p.timeline.cameraMotionClips)
                if (c.id == id) { c.timing = adjusted; break; }
            EditorTimelineMath::normalizeCameraMotionOrder(p.timeline.cameraMotionClips);
        } else {
            for (auto &c : p.timeline.screenMotionClips)
                if (c.id == id) { c.timing = adjusted; break; }
            EditorTimelineMath::normalizeScreenMotionOrder(p.timeline.screenMotionClips);
        }
    });
}

void EditorTimelineController::endMotionDrag(bool commit) {
    if (!m_motionDrag)
        return;
    const bool isCam = m_motionDrag->isCamera;
    m_motionDrag.reset();
    m_snap.reset();
    emit snapChanged();
    if (!m_store)
        return;
    if (!commit) {
        m_store->cancelInteraction();
        return;
    }
    try {
        m_store->commitInteraction(isCam ? QStringLiteral("调整摄像运动")
                                         : QStringLiteral("调整屏幕 3D"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removeMotionById(const QString &track, const QString &id) {
    if (!m_store)
        return;
    try {
        if (track == QLatin1String("camera")) {
            const auto next = removingCameraMotion(m_store->project().timeline, id);
            m_store->replaceTimeline(next, QStringLiteral("删除摄像运动"));
            m_store->setSelection(EditorSelection{EditorSelection::Kind::camera});
        } else {
            const auto next = removingScreenMotion(m_store->project().timeline, id);
            m_store->replaceTimeline(next, QStringLiteral("删除屏幕 3D"));
            m_store->setSelection(EditorSelection{EditorSelection::Kind::screenMotionTrack});
        }
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::beginOverlayDrag(const QString &kind, const QString &id,
                                                const QString &mode) {
    cancelActiveGesture();
    if (!m_store || kind == QLatin1String("screenEffect"))
        return;
    const auto &tl = m_store->project().timeline;
    const auto edge = edgeModeFromString(mode);
    std::optional<OverlayTiming> foundTiming;
    EditorSelection::Kind selKind = EditorSelection::Kind::mosaic;
    if (kind == QLatin1String("sticker")) {
        selKind = EditorSelection::Kind::sticker;
        for (const auto &c : tl.stickerClips)
            if (c.id == id) { foundTiming = c.timing; break; }
    } else if (kind == QLatin1String("video")) {
        selKind = EditorSelection::Kind::videoClip;
        for (const auto &c : tl.videoClips)
            if (c.id == id) { foundTiming = c.timing; break; }
    } else if (kind == QLatin1String("animation")) {
        selKind = EditorSelection::Kind::animation;
        for (const auto &c : tl.animationClips)
            if (c.id == id) { foundTiming = c.timing; break; }
    } else {
        for (const auto &c : tl.mosaicClips)
            if (c.id == id) { foundTiming = c.timing; break; }
    }
    if (!foundTiming)
        return;
    if (m_playback)
        m_playback->pause(false);
    OverlayDragState state{kind, id, *foundTiming, edge, {}};
    if (edge == TimelineEdgeMode::move && isMultiSelected(selKind, id)) {
        for (const auto &peer : m_multiSelection) {
            if (peer.kind == selKind && peer.id == id)
                continue;
            if (peer.kind == EditorSelection::Kind::mosaic) {
                for (const auto &c : tl.mosaicClips)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            } else if (peer.kind == EditorSelection::Kind::sticker) {
                for (const auto &c : tl.stickerClips)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            } else if (peer.kind == EditorSelection::Kind::videoClip) {
                for (const auto &c : tl.videoClips)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            } else if (peer.kind == EditorSelection::Kind::animation) {
                for (const auto &c : tl.animationClips)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            } else if (peer.kind == EditorSelection::Kind::audioClip) {
                for (const auto &c : tl.audioClips)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            } else if (peer.kind == EditorSelection::Kind::subtitle) {
                for (const auto &c : tl.subtitleCues)
                    if (c.id == peer.id) state.groupPeers.push_back({peer, c.timing});
            }
        }
    }
    m_overlayDrag = std::move(state);
    m_store->beginInteraction(EditorTool::select, EditorSelection{selKind, id});
}

void EditorTimelineController::updateOverlayDrag(double deltaSeconds, double documentWidth,
                                                 bool shiftHeld) {
    if (!m_store || !m_overlayDrag || duration() <= 0.0)
        return;
    const auto &orig = m_overlayDrag->origin;
    double delta = deltaSeconds;
    if (snappingEnabled() && documentWidth > 0.0) {
        const QVector<double> offsets =
            m_overlayDrag->mode == TimelineEdgeMode::move     ? QVector<double>{0.0, orig.duration}
            : m_overlayDrag->mode == TimelineEdgeMode::leading ? QVector<double>{0.0}
                                                              : QVector<double>{orig.duration};
        const double snapped = m_snap.resolve(
            orig.startTime + deltaSeconds, offsets, {orig.startTime, orig.endTime()},
            documentWidth / std::max(duration(), 0.001), shiftHeld,
            [&] { return magneticTargets(m_overlayDrag->id); });
        delta = snapped - orig.startTime;
    }
    OverlayTiming next = orig;
    const double dur = duration();
    if (m_overlayDrag->mode == TimelineEdgeMode::move) {
        next.startTime = std::clamp(orig.startTime + delta, 0.0, std::max(dur - orig.duration, 0.0));
    } else if (m_overlayDrag->mode == TimelineEdgeMode::leading) {
        const double newStart =
            std::clamp(orig.startTime + delta, 0.0, std::max(orig.endTime() - kMinimumEffectDuration, 0.0));
        next.startTime = newStart;
        next.duration = orig.endTime() - newStart;
    } else {
        const double newEnd = std::clamp(orig.endTime() + delta,
                                         orig.startTime + kMinimumEffectDuration, dur);
        next.duration = newEnd - orig.startTime;
    }
    const double appliedDelta = next.startTime - orig.startTime;
    m_snap.validate({next.startTime, next.endTime()});
    emit snapChanged();
    const QString kind = m_overlayDrag->kind;
    const QString id = m_overlayDrag->id;
    const auto peers = m_overlayDrag->groupPeers;
    m_store->updateInteraction([kind, id, next, peers, appliedDelta, dur](RecorderProject &p) {
        if (kind == QLatin1String("sticker")) {
            for (auto &c : p.timeline.stickerClips)
                if (c.id == id) { c.timing = next; break; }
        } else if (kind == QLatin1String("video")) {
            for (auto &c : p.timeline.videoClips)
                if (c.id == id) { c.timing = next; break; }
        } else if (kind == QLatin1String("animation")) {
            for (auto &c : p.timeline.animationClips)
                if (c.id == id) { c.timing = next; break; }
        } else {
            for (auto &c : p.timeline.mosaicClips)
                if (c.id == id) { c.timing = next; break; }
        }
        for (const auto &[peerSel, peerOrig] : peers) {
            OverlayTiming shifted = peerOrig;
            shifted.startTime =
                std::clamp(peerOrig.startTime + appliedDelta, 0.0, std::max(dur - peerOrig.duration, 0.0));
            if (peerSel.kind == EditorSelection::Kind::mosaic) {
                for (auto &c : p.timeline.mosaicClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::sticker) {
                for (auto &c : p.timeline.stickerClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::videoClip) {
                for (auto &c : p.timeline.videoClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::animation) {
                for (auto &c : p.timeline.animationClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::audioClip) {
                for (auto &c : p.timeline.audioClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::subtitle) {
                for (auto &c : p.timeline.subtitleCues)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            }
        }
    });
}

void EditorTimelineController::endOverlayDrag(bool commit) {
    if (!m_overlayDrag)
        return;
    const QString kind = m_overlayDrag->kind;
    const bool isGroup = !m_overlayDrag->groupPeers.isEmpty();
    m_overlayDrag.reset();
    m_snap.reset();
    emit snapChanged();
    if (!m_store)
        return;
    if (!commit) {
        m_store->cancelInteraction();
        return;
    }
    try {
        m_store->commitInteraction(isGroup ? QStringLiteral("移动所选片段")
                                   : kind == QLatin1String("sticker") ? QStringLiteral("调整贴图时间")
                                   : kind == QLatin1String("video") ? QStringLiteral("调整画中画时间")
                                   : kind == QLatin1String("animation") ? QStringLiteral("调整动效时间")
                                                                        : QStringLiteral("调整叠加时间"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removeOverlayById(const QString &kind, const QString &id) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        if (kind == QLatin1String("sticker"))
            tl.stickerClips.removeIf([&](const StickerClip &c) { return c.id == id; });
        else if (kind == QLatin1String("video"))
            tl.videoClips.removeIf([&](const VideoClip &c) { return c.id == id; });
        else if (kind == QLatin1String("animation"))
            tl.animationClips.removeIf([&](const AnimationClip &c) { return c.id == id; });
        else if (kind == QLatin1String("screenEffect"))
            tl.screenEffectClips.removeIf([&](const ScreenEffectClip &c) { return c.id == id; });
        else
            tl.mosaicClips.removeIf([&](const MosaicClip &c) { return c.id == id; });
        m_store->replaceTimeline(tl, QStringLiteral("删除叠加内容"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

// MARK: - Audio Detach / Re-attach & Audio Lane (Batch B)

void EditorTimelineController::detachSelectedAudio() {
    if (!m_store || !m_store->selection())
        return;
    if (m_store->selection()->kind == EditorSelection::Kind::primarySegment)
        detachAudioFromSegment(m_store->selection()->id);
}

void EditorTimelineController::reattachSelectedAudio() {
    if (!m_store || !m_store->selection())
        return;
    reattachAudioForId(m_store->selection()->id);
}

void EditorTimelineController::detachAudioFromSegment(const QString &segmentId) {
    if (!m_store || !m_mediaSession || !m_mediaSession->prepared())
        return;
    const auto map = currentTimelineMap();
    if (!map)
        return;
    const auto &project = m_store->project();
    if (project.timeline.isPrimarySegmentAudioDetached(segmentId))
        return;
    const auto &prepared = *m_mediaSession->prepared();
    const auto &plan = prepared.plan();
    const auto overrides = project.timeline.primarySegmentAudioOverrides.value(segmentId);
    const QString pkgPath =
        (m_context && m_context->resources.session) ? m_context->resources.session->packagePath : QString{};

    QVector<AudioClip> clips;
    auto collectSlices = [&](const std::optional<TimelineMediaPlan> &audioPlan,
                             const std::optional<EditorMediaInput> &defaultInput,
                             bool isMicrophone) {
        if (!audioPlan || !defaultInput)
            return;
        const double vol = isMicrophone ? overrides.microphoneVolume.value_or(project.audio.microphoneVolume)
                                        : overrides.systemVolume.value_or(project.audio.systemVolume);
        const bool muted = isMicrophone ? overrides.isMicrophoneMuted.value_or(project.audio.isMicrophoneMuted)
                                        : overrides.isSystemMuted.value_or(project.audio.isSystemMuted);
        for (const auto &slice : audioPlan->slices()) {
            if (slice.segmentId != segmentId)
                continue;
            const QString absPath =
                slice.sourcePathOverride.isEmpty() ? defaultInput->path : slice.sourcePathOverride;
            QString storedPath = absPath;
            if (!pkgPath.isEmpty()) {
                const QString rel = QDir(pkgPath).relativeFilePath(absPath);
                if (!rel.startsWith(QStringLiteral("..")))
                    storedPath = rel;
            }
            AudioClip clip;
            clip.timing = OverlayTiming{slice.outputStart, slice.duration};
            clip.sourcePath = storedPath;
            clip.sourceStart = std::max(slice.sourceStart, 0.0);
            clip.playbackRate = slice.sourceTimeScale;
            clip.volume = vol;
            clip.isMuted = muted;
            clip.name = isMicrophone ? QStringLiteral("分离麦克风") : QStringLiteral("分离系统音");
            VideoAudioOrigin origin;
            origin.microphone = isMicrophone;
            origin.normalizesAsVoice = isMicrophone;
            origin.isRecordingSound = true;
            clip.videoOrigin = origin;
            clips.push_back(std::move(clip));
        }
    };
    collectSlices(plan.systemAudio, prepared.request.source, false);
    collectSlices(plan.microphone, prepared.request.microphone, true);
    if (clips.isEmpty()) {
        emit errorOccurred(QStringLiteral("当前片段没有可分离的音频轨。"));
        return;
    }
    try {
        auto tl = project.timeline;
        const QString firstId = tl.detachPrimarySegmentAudio(segmentId, *map, std::move(clips));
        if (firstId.isEmpty())
            return;
        m_store->replaceTimeline(tl, QStringLiteral("分离音频"));
        m_audioTrackVisible = true;
        emit visibilityChanged();
        selectAudioClip(firstId);
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::reattachAudioForId(const QString &segmentOrClipId) {
    if (!m_store || segmentOrClipId.isEmpty())
        return;
    auto tl = m_store->project().timeline;
    QString groupId = tl.detachedGroupForPrimarySegment(segmentOrClipId);
    QString ownerSegId = groupId.isEmpty() ? QString{} : segmentOrClipId;
    if (groupId.isEmpty()) {
        for (const auto &c : tl.audioClips) {
            if (c.id == segmentOrClipId && c.videoOrigin && !c.videoOrigin->group.isEmpty()) {
                groupId = c.videoOrigin->group;
                break;
            }
        }
        if (!groupId.isEmpty()) {
            for (auto it = tl.primarySegmentAudioOverrides.cbegin();
                 it != tl.primarySegmentAudioOverrides.cend(); ++it) {
                if (it->videoAudio && it->videoAudio->isDetached() &&
                    it->videoAudio->group == groupId) {
                    ownerSegId = it.key();
                    break;
                }
            }
        }
    }
    if (groupId.isEmpty() || !tl.reattachVideoAudio(groupId))
        return;
    try {
        m_store->replaceTimeline(tl, QStringLiteral("重新关联到原视频"));
        if (!ownerSegId.isEmpty())
            selectPrimarySegment(ownerSegId);
        else
            clearSelection();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::beginAudioClipDrag(const QString &id, const QString &mode) {
    cancelActiveGesture();
    if (!m_store)
        return;
    const auto &tl = m_store->project().timeline;
    const auto edge = edgeModeFromString(mode);
    for (const auto &c : tl.audioClips) {
        if (c.id != id)
            continue;
        if (m_playback)
            m_playback->pause(false);
        AudioDragState state{id, c.timing, c.sourceStart, c.playbackRate, edge, {}};
        if (edge == TimelineEdgeMode::move && isMultiSelected(EditorSelection::Kind::audioClip, id)) {
            for (const auto &peer : m_multiSelection) {
                if (peer.kind == EditorSelection::Kind::audioClip && peer.id == id)
                    continue;
                if (peer.kind == EditorSelection::Kind::audioClip) {
                    for (const auto &a : tl.audioClips)
                        if (a.id == peer.id) state.groupPeers.push_back({peer, a.timing});
                } else if (peer.kind == EditorSelection::Kind::mosaic) {
                    for (const auto &m : tl.mosaicClips)
                        if (m.id == peer.id) state.groupPeers.push_back({peer, m.timing});
                } else if (peer.kind == EditorSelection::Kind::sticker) {
                    for (const auto &s : tl.stickerClips)
                        if (s.id == peer.id) state.groupPeers.push_back({peer, s.timing});
                } else if (peer.kind == EditorSelection::Kind::videoClip) {
                    for (const auto &v : tl.videoClips)
                        if (v.id == peer.id) state.groupPeers.push_back({peer, v.timing});
                }
            }
        }
        m_audioDrag = std::move(state);
        m_store->beginInteraction(EditorTool::select,
                                  EditorSelection{EditorSelection::Kind::audioClip, id});
        return;
    }
}

void EditorTimelineController::updateAudioClipDrag(double deltaSeconds, double documentWidth,
                                                   bool shiftHeld) {
    if (!m_store || !m_audioDrag || duration() <= 0.0)
        return;
    const auto &orig = m_audioDrag->origin;
    double delta = deltaSeconds;
    if (snappingEnabled() && documentWidth > 0.0) {
        const QVector<double> offsets =
            m_audioDrag->mode == TimelineEdgeMode::move     ? QVector<double>{0.0, orig.duration}
            : m_audioDrag->mode == TimelineEdgeMode::leading ? QVector<double>{0.0}
                                                            : QVector<double>{orig.duration};
        const double snapped = m_snap.resolve(
            orig.startTime + deltaSeconds, offsets, {orig.startTime, orig.endTime()},
            documentWidth / std::max(duration(), 0.001), shiftHeld,
            [&] { return magneticTargets(m_audioDrag->id); });
        delta = snapped - orig.startTime;
    }
    OverlayTiming next = orig;
    double nextSourceStart = m_audioDrag->originSourceStart;
    const double dur = duration();
    if (m_audioDrag->mode == TimelineEdgeMode::move) {
        next.startTime = std::clamp(orig.startTime + delta, 0.0, std::max(dur - orig.duration, 0.0));
    } else if (m_audioDrag->mode == TimelineEdgeMode::leading) {
        const double minStart = std::max(0.0, orig.startTime - m_audioDrag->originSourceStart /
                                                                   std::max(m_audioDrag->playbackRate, 0.1));
        const double newStart =
            std::clamp(orig.startTime + delta, minStart, std::max(orig.endTime() - kMinimumEffectDuration, minStart));
        next.startTime = newStart;
        next.duration = orig.endTime() - newStart;
        nextSourceStart = std::max(0.0, m_audioDrag->originSourceStart +
                                            (newStart - orig.startTime) * m_audioDrag->playbackRate);
    } else {
        const double newEnd = std::clamp(orig.endTime() + delta,
                                         orig.startTime + kMinimumEffectDuration, dur);
        next.duration = newEnd - orig.startTime;
    }
    const double appliedDelta = next.startTime - orig.startTime;
    m_snap.validate({next.startTime, next.endTime()});
    emit snapChanged();
    const QString id = m_audioDrag->id;
    const auto peers = m_audioDrag->groupPeers;
    m_store->updateInteraction([id, next, nextSourceStart, peers, appliedDelta, dur](RecorderProject &p) {
        for (auto &c : p.timeline.audioClips) {
            if (c.id == id) {
                c.timing = next;
                c.sourceStart = nextSourceStart;
                break;
            }
        }
        for (const auto &[peerSel, peerOrig] : peers) {
            OverlayTiming shifted = peerOrig;
            shifted.startTime =
                std::clamp(peerOrig.startTime + appliedDelta, 0.0, std::max(dur - peerOrig.duration, 0.0));
            if (peerSel.kind == EditorSelection::Kind::audioClip) {
                for (auto &c : p.timeline.audioClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::mosaic) {
                for (auto &c : p.timeline.mosaicClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::sticker) {
                for (auto &c : p.timeline.stickerClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::videoClip) {
                for (auto &c : p.timeline.videoClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            }
        }
    });
}

void EditorTimelineController::endAudioClipDrag(bool commit) {
    if (!m_audioDrag)
        return;
    const bool isGroup = !m_audioDrag->groupPeers.isEmpty();
    m_audioDrag.reset();
    m_snap.reset();
    emit snapChanged();
    if (!m_store)
        return;
    if (!commit) {
        m_store->cancelInteraction();
        return;
    }
    try {
        m_store->commitInteraction(isGroup ? QStringLiteral("移动所选片段")
                                           : QStringLiteral("调整音频片段"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removeAudioClipById(const QString &id) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        tl.audioClips.removeIf([&](const AudioClip &c) { return c.id == id; });
        m_store->replaceTimeline(tl, QStringLiteral("删除音频片段"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

QString EditorTimelineController::addSubtitleAtPlayhead(const QString &text) {
    if (!m_store)
        return {};
    const double dur = duration();
    const double start =
        m_playback ? std::clamp(m_playback->outputTime(), 0.0, std::max(dur - 0.1, 0.0)) : 0.0;
    const double cueDur =
        dur > 0.1 ? std::clamp(2.5, 0.2, std::max(dur - start, 0.2)) : 2.5;
    SubtitleCue cue;
    cue.timing = OverlayTiming{start, cueDur};
    cue.text = text.trimmed().isEmpty() ? QStringLiteral("字幕文本") : text;
    try {
        auto tl = m_store->project().timeline;
        tl.subtitleCues.push_back(cue);
        std::stable_sort(tl.subtitleCues.begin(), tl.subtitleCues.end(),
                         [](const SubtitleCue &a, const SubtitleCue &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        m_subtitleTrackVisible = true;
        m_store->replaceTimeline(tl, QStringLiteral("添加字幕"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::subtitle, cue.id});
        emit visibilityChanged();
        emit timelineChanged();
        return cue.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

void EditorTimelineController::beginSubtitleDrag(const QString &id, const QString &mode) {
    if (!m_store)
        return;
    cancelActiveGesture();
    const auto &tl = m_store->project().timeline;
    for (const auto &c : tl.subtitleCues) {
        if (c.id != id)
            continue;
        if (m_playback)
            m_playback->pause(false);
        const auto edge = mode == QLatin1String("leading")  ? TimelineEdgeMode::leading
                        : mode == QLatin1String("trailing") ? TimelineEdgeMode::trailing
                                                            : TimelineEdgeMode::move;
        SubtitleDragState state{id, c.timing, edge, {}};
        if (edge == TimelineEdgeMode::move && isMultiSelected(EditorSelection::Kind::subtitle, id)) {
            for (const auto &peer : m_multiSelection) {
                if (peer.kind == EditorSelection::Kind::subtitle && peer.id == id)
                    continue;
                if (peer.kind == EditorSelection::Kind::subtitle) {
                    for (const auto &s : tl.subtitleCues)
                        if (s.id == peer.id) state.groupPeers.push_back({peer, s.timing});
                } else if (peer.kind == EditorSelection::Kind::audioClip) {
                    for (const auto &a : tl.audioClips)
                        if (a.id == peer.id) state.groupPeers.push_back({peer, a.timing});
                } else if (peer.kind == EditorSelection::Kind::mosaic) {
                    for (const auto &m : tl.mosaicClips)
                        if (m.id == peer.id) state.groupPeers.push_back({peer, m.timing});
                } else if (peer.kind == EditorSelection::Kind::sticker) {
                    for (const auto &s : tl.stickerClips)
                        if (s.id == peer.id) state.groupPeers.push_back({peer, s.timing});
                } else if (peer.kind == EditorSelection::Kind::videoClip) {
                    for (const auto &v : tl.videoClips)
                        if (v.id == peer.id) state.groupPeers.push_back({peer, v.timing});
                }
            }
        }
        m_subtitleDrag = std::move(state);
        m_store->beginInteraction(EditorTool::select,
                                  EditorSelection{EditorSelection::Kind::subtitle, id});
        return;
    }
}

void EditorTimelineController::updateSubtitleDrag(double deltaSeconds, double documentWidth,
                                                  bool shiftHeld) {
    if (!m_store || !m_subtitleDrag || duration() <= 0.0)
        return;
    const auto &orig = m_subtitleDrag->origin;
    double delta = deltaSeconds;
    if (snappingEnabled() && documentWidth > 0.0) {
        const QVector<double> offsets =
            m_subtitleDrag->mode == TimelineEdgeMode::move     ? QVector<double>{0.0, orig.duration}
            : m_subtitleDrag->mode == TimelineEdgeMode::leading ? QVector<double>{0.0}
                                                                : QVector<double>{orig.duration};
        const double snapped = m_snap.resolve(
            orig.startTime + deltaSeconds, offsets, {orig.startTime, orig.endTime()},
            documentWidth / std::max(duration(), 0.001), shiftHeld,
            [&] { return magneticTargets(m_subtitleDrag->id); });
        delta = snapped - orig.startTime;
    }
    OverlayTiming next = orig;
    const double dur = duration();
    if (m_subtitleDrag->mode == TimelineEdgeMode::move) {
        next.startTime = std::clamp(orig.startTime + delta, 0.0, std::max(dur - orig.duration, 0.0));
    } else if (m_subtitleDrag->mode == TimelineEdgeMode::leading) {
        const double newStart = std::clamp(
            orig.startTime + delta, 0.0, std::max(orig.endTime() - kMinimumEffectDuration, 0.0));
        next.startTime = newStart;
        next.duration = orig.endTime() - newStart;
    } else {
        const double newEnd =
            std::clamp(orig.endTime() + delta, orig.startTime + kMinimumEffectDuration, dur);
        next.duration = newEnd - orig.startTime;
    }
    const double appliedDelta = next.startTime - orig.startTime;
    m_snap.validate({next.startTime, next.endTime()});
    emit snapChanged();
    const QString id = m_subtitleDrag->id;
    const auto peers = m_subtitleDrag->groupPeers;
    m_store->updateInteraction([id, next, peers, appliedDelta, dur](RecorderProject &p) {
        for (auto &c : p.timeline.subtitleCues) {
            if (c.id == id) {
                c.timing = next;
                break;
            }
        }
        for (const auto &[peerSel, peerOrig] : peers) {
            OverlayTiming shifted = peerOrig;
            shifted.startTime = std::clamp(peerOrig.startTime + appliedDelta, 0.0,
                                           std::max(dur - peerOrig.duration, 0.0));
            if (peerSel.kind == EditorSelection::Kind::subtitle) {
                for (auto &c : p.timeline.subtitleCues)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::audioClip) {
                for (auto &c : p.timeline.audioClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::mosaic) {
                for (auto &c : p.timeline.mosaicClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::sticker) {
                for (auto &c : p.timeline.stickerClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            } else if (peerSel.kind == EditorSelection::Kind::videoClip) {
                for (auto &c : p.timeline.videoClips)
                    if (c.id == peerSel.id) { c.timing = shifted; break; }
            }
        }
    });
}

void EditorTimelineController::endSubtitleDrag(bool commit) {
    if (!m_subtitleDrag)
        return;
    const bool isGroup = !m_subtitleDrag->groupPeers.isEmpty();
    m_subtitleDrag.reset();
    m_snap.reset();
    emit snapChanged();
    if (!m_store)
        return;
    if (!commit) {
        m_store->cancelInteraction();
        return;
    }
    try {
        m_store->commitInteraction(isGroup ? QStringLiteral("移动所选片段")
                                           : QStringLiteral("调整字幕时间"));
    } catch (const std::exception &e) {
        m_store->cancelInteraction();
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::removeSubtitleById(const QString &id) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        tl.subtitleCues.removeIf([&](const SubtitleCue &c) { return c.id == id; });
        m_store->replaceTimeline(tl, QStringLiteral("删除字幕"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::canvas});
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

int EditorTimelineController::importSrtFile(const QString &filePath) {
    if (!m_store || filePath.trimmed().isEmpty())
        return 0;
    constexpr qint64 kMaxSrtBytes = 16LL * 1024 * 1024;
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        emit errorOccurred(QStringLiteral("无法读取字幕文件：%1").arg(filePath));
        return 0;
    }
    if (file.size() > kMaxSrtBytes) {
        emit errorOccurred(QStringLiteral("字幕文件过大（超过 16 MB），已拒绝读取。"));
        return 0;
    }
    const QByteArray raw = file.read(kMaxSrtBytes);
    QString content;
    if (raw.startsWith("\xFF\xFE")) {
        QStringDecoder dec(QStringDecoder::Utf16LE);
        content = dec(raw.mid(2));
    } else if (raw.startsWith("\xFE\xFF")) {
        QStringDecoder dec(QStringDecoder::Utf16BE);
        content = dec(raw.mid(2));
    } else {
        const QByteArray utf8Bytes = raw.startsWith("\xEF\xBB\xBF") ? raw.mid(3) : raw;
        QStringDecoder utf8Dec(QStringDecoder::Utf8);
        const QString decoded = utf8Dec(utf8Bytes);
        if (!utf8Dec.hasError()) {
            content = decoded;
        } else {
            QStringDecoder sysDec(QStringDecoder::System);
            content = sysDec(raw);
        }
    }
    auto parsed = SubtitleSrt::parse(content);
    if (parsed.isEmpty()) {
        emit errorOccurred(QStringLiteral("未在文件中解析到有效 SRT 字幕条目。"));
        return 0;
    }
    try {
        auto tl = m_store->project().timeline;
        for (const auto &cue : parsed)
            tl.subtitleCues.push_back(cue);
        std::stable_sort(tl.subtitleCues.begin(), tl.subtitleCues.end(),
                         [](const SubtitleCue &a, const SubtitleCue &b) {
                             return a.timing.startTime < b.timing.startTime;
                         });
        m_subtitleTrackVisible = true;
        m_store->replaceTimeline(tl, QStringLiteral("导入 SRT 字幕"));
        m_store->setSelection(EditorSelection{EditorSelection::Kind::subtitle, parsed.first().id});
        emit visibilityChanged();
        emit timelineChanged();
        return int(parsed.size());
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return 0;
    }
}

int EditorTimelineController::importSrtUrl(const QUrl &url) {
    return importSrtFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

bool EditorTimelineController::exportSrtFile(const QString &filePath) const {
    if (!m_store || filePath.trimmed().isEmpty())
        return false;
    const auto &cues = m_store->project().timeline.subtitleCues;
    if (cues.isEmpty())
        return false;
    const QByteArray utf8 = SubtitleSrt::format(cues).toUtf8();
    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(utf8) != utf8.size() || !file.commit()) {
        file.cancelWriting();
        return false;
    }
    return true;
}

bool EditorTimelineController::exportSrtUrl(const QUrl &url) const {
    return exportSrtFile(url.isLocalFile() ? url.toLocalFile() : url.toString());
}

void EditorTimelineController::setAudioClipVolume(const QString &id, double volume) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        for (auto &c : tl.audioClips)
            if (c.id == id) { c.volume = std::clamp(volume, 0.0, 2.0); break; }
        m_store->replaceTimeline(tl, QStringLiteral("调整音频片段音量"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::setAudioClipMuted(const QString &id, bool muted) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        for (auto &c : tl.audioClips)
            if (c.id == id) { c.isMuted = muted; break; }
        m_store->replaceTimeline(tl, muted ? QStringLiteral("静音音频片段")
                                           : QStringLiteral("取消静音音频片段"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::setAudioClipFades(const QString &id, double fadeIn, double fadeOut) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        for (auto &c : tl.audioClips) {
            if (c.id == id) {
                c.fadeIn = std::clamp(fadeIn, 0.0, std::min(c.timing.duration * 0.5, 30.0));
                c.fadeOut = std::clamp(fadeOut, 0.0, std::min(c.timing.duration * 0.5, 30.0));
                break;
            }
        }
        m_store->replaceTimeline(tl, QStringLiteral("调整音频淡入淡出"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::setOverlayAboveCamera(const QString &kind, const QString &id,
                                                     bool aboveCamera) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        if (kind == QLatin1String("sticker")) {
            for (auto &c : tl.stickerClips)
                if (c.id == id) { c.aboveCamera = aboveCamera; break; }
        } else if (kind == QLatin1String("video")) {
            for (auto &c : tl.videoClips)
                if (c.id == id) { c.aboveCamera = aboveCamera; break; }
        } else if (kind == QLatin1String("animation")) {
            for (auto &c : tl.animationClips)
                if (c.id == id) { c.aboveCamera = aboveCamera; break; }
        }
        m_store->replaceTimeline(tl, aboveCamera ? QStringLiteral("置于摄像头上方")
                                                 : QStringLiteral("置于摄像头下方"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::setVideoClipProperties(const QString &id, double playbackRate,
                                                      double cornerRadius, double volume,
                                                      double width, double opacity,
                                                      bool aboveCamera) {
    if (!m_store)
        return;
    try {
        auto tl = m_store->project().timeline;
        for (auto &c : tl.videoClips) {
            if (c.id == id) {
                c.playbackRate = std::clamp(playbackRate, 0.25, 4.0);
                c.cornerRadius = std::clamp(cornerRadius, 0.0, 200.0);
                c.volume = std::clamp(volume, 0.0, 2.0);
                c.width = std::clamp(width, 0.05, 1.5);
                c.opacity = std::clamp(opacity, 0.0, 1.0);
                c.aboveCamera = aboveCamera;
                break;
            }
        }
        m_store->replaceTimeline(tl, QStringLiteral("调整画中画视频"));
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::seekRecordingMarker(const QString &id) {
    if (!m_playback)
        return;
    for (const auto &v : recordingMarkers()) {
        const auto m = v.toMap();
        if (m.value("id").toString() == id) {
            m_playback->seek(m.value("outputTime").toDouble(), true);
            return;
        }
    }
}

QString EditorTimelineController::addSourceAwareMarkerAtPlayhead(const QString &label) {
    if (!m_store)
        return {};
    const auto map = currentTimelineMap();
    if (!map)
        return {};
    const double playhead = m_playback ? std::clamp(m_playback->outputTime(), 0.0, map->duration()) : 0.0;
    const auto seg = map->segmentAt(playhead);
    if (!seg)
        return {};
    const double srcTime = std::max(seg->sourceStart + (playhead - seg->outputStart) * seg->playbackRate, 0.0);
    RecorderProject next = m_store->project();
    qint64 maxNum = 0;
    for (const auto &m : next.recordingMarkers)
        maxNum = std::max(maxNum, m.number);
    RecordingMarker marker;
    marker.sourceTime = srcTime;
    marker.number = maxNum + 1;
    marker.sourceId = seg->resolvedSourceId();
    marker.label = label.trimmed();
    next.recordingMarkers.push_back(marker);
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("添加时间线标记"));
        emit timelineChanged();
        return marker.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

void EditorTimelineController::removeRecordingMarker(const QString &id) {
    if (!m_store)
        return;
    try {
        RecorderProject next = m_store->project();
        next.recordingMarkers.removeIf([&](const RecordingMarker &m) { return m.id == id; });
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("删除录制标记"));
        emit timelineChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

QString EditorTimelineController::addMarkerAt(double outputTime, double durationSeconds,
                                              const QString &label, const QString &kind) {
    if (!m_store)
        return {};
    const auto map = currentTimelineMap();
    if (!map)
        return {};
    const double totalDur = map->duration();
    const double clampedStart = std::clamp(outputTime, 0.0, totalDur);
    const auto seg = map->segmentAt(clampedStart);
    if (!seg)
        return {};
    const double srcTime =
        std::max(seg->sourceStart + (clampedStart - seg->outputStart) * seg->playbackRate, 0.0);
    RecorderProject next = m_store->project();
    qint64 maxNum = 0;
    for (const auto &m : next.recordingMarkers)
        maxNum = std::max(maxNum, m.number);
    RecordingMarker marker;
    marker.sourceTime = srcTime;
    marker.number = maxNum + 1;
    marker.sourceId = seg->resolvedSourceId();
    marker.label = label.trimmed();
    if (std::isfinite(durationSeconds) && durationSeconds > 1e-4)
        marker.duration = std::min(durationSeconds, std::max(0.0, totalDur - clampedStart));
    const QString cleanKind = kind.trimmed();
    if (cleanKind == QLatin1String("note") || cleanKind == QLatin1String("done"))
        marker.kind = cleanKind;
    next.recordingMarkers.push_back(marker);
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, marker.isRange() ? QStringLiteral("添加范围标记")
                                                    : QStringLiteral("添加时间线标记"));
        emit timelineChanged();
        return marker.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

bool EditorTimelineController::renameMarker(const QString &id, const QString &label) {
    if (!m_store || id.isEmpty())
        return false;
    RecorderProject next = m_store->project();
    bool found = false;
    for (auto &m : next.recordingMarkers) {
        if (m.id == id) {
            m.label = label.trimmed();
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("重命名标记"));
        emit timelineChanged();
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

bool EditorTimelineController::updateMarkerRange(const QString &id, double outputStart,
                                                 double outputDuration) {
    if (!m_store || id.isEmpty())
        return false;
    const auto map = currentTimelineMap();
    if (!map)
        return false;
    const double totalDur = map->duration();
    const double clampedStart = std::clamp(outputStart, 0.0, totalDur);
    const auto seg = map->segmentAt(clampedStart);
    if (!seg)
        return false;
    const double srcTime =
        std::max(seg->sourceStart + (clampedStart - seg->outputStart) * seg->playbackRate, 0.0);
    RecorderProject next = m_store->project();
    bool found = false;
    for (auto &m : next.recordingMarkers) {
        if (m.id == id) {
            m.sourceTime = srcTime;
            m.sourceId = seg->resolvedSourceId();
            m.duration = (std::isfinite(outputDuration) && outputDuration > 1e-4)
                             ? std::min(outputDuration, std::max(0.0, totalDur - clampedStart))
                             : 0.0;
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("调整范围标记"));
        emit timelineChanged();
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

bool EditorTimelineController::setMarkerStatus(const QString &id, const QString &status) {
    if (!m_store || id.isEmpty())
        return false;
    const QString s = status.trimmed();
    QString normalized;
    if (s == QLatin1String("note") || s == QLatin1String("done"))
        normalized = s;
    RecorderProject next = m_store->project();
    bool found = false;
    for (auto &m : next.recordingMarkers) {
        if (m.id == id) {
            m.kind = normalized;
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("更新标记状态"));
        emit timelineChanged();
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

bool EditorTimelineController::clearAllMarkers() {
    if (!m_store || m_store->project().recordingMarkers.isEmpty())
        return false;
    RecorderProject next = m_store->project();
    next.recordingMarkers.clear();
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("清除所有标记"));
        emit timelineChanged();
        return true;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return false;
    }
}

bool EditorTimelineController::canJoinSeam(const QString &leftId, const QString &rightId) const {
    if (!m_store || fullSourceDuration() <= 0.0)
        return false;
    return inspectPrimarySeam(m_store->previewProject().timeline, leftId, rightId,
                              fullSourceDuration())
        .canJoin;
}

bool EditorTimelineController::canRecoverSeamGap(const QString &leftId,
                                                 const QString &rightId) const {
    if (!m_store || fullSourceDuration() <= 0.0)
        return false;
    return inspectPrimarySeam(m_store->previewProject().timeline, leftId, rightId,
                              fullSourceDuration())
        .canRecoverGap;
}

bool EditorTimelineController::joinSegmentsAtSeam(const QString &leftId, const QString &rightId) {
    if (!canJoinSeam(leftId, rightId) || isTrackLocked(QStringLiteral("primary")))
        return false;
    mergeAdjacentSegments(leftId, rightId);
    return true;
}

bool EditorTimelineController::recoverSeamGap(const QString &leftId, const QString &rightId) {
    if (!canRecoverSeamGap(leftId, rightId) || isTrackLocked(QStringLiteral("primary")))
        return false;
    restoreCutGap(leftId, rightId);
    return true;
}

QVariantMap EditorTimelineController::trackLocks() const {
    const TimelineTrackLocks locks = m_store ? m_store->previewProject().timeline.trackLocks
                                             : TimelineTrackLocks{};
    return QVariantMap{
        {QStringLiteral("primary"), locks.primary},
        {QStringLiteral("zoom"), locks.zoom},
        {QStringLiteral("screenMotion"), locks.screenMotion},
        {QStringLiteral("cameraMotion"), locks.cameraMotion},
        {QStringLiteral("overlays"), locks.overlays},
        {QStringLiteral("audio"), locks.audio},
        {QStringLiteral("subtitles"), locks.subtitles},
    };
}

bool EditorTimelineController::isTrackLocked(const QString &trackName) const {
    return m_store && m_store->previewProject().timeline.trackLocks.isLocked(trackName);
}

void EditorTimelineController::setTrackLocked(const QString &trackName, bool locked) {
    if (!m_store)
        return;
    auto tl = m_store->project().timeline;
    if (tl.trackLocks.isLocked(trackName) == locked)
        return;
    tl.trackLocks.setLocked(trackName, locked);
    try {
        m_store->replaceTimeline(tl, locked ? QStringLiteral("锁定轨道") : QStringLiteral("解锁轨道"));
        emit timelineChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::toggleTrackLock(const QString &trackName) {
    setTrackLocked(trackName, !isTrackLocked(trackName));
}

bool EditorTimelineController::startVoiceoverRecording() {
    if (!m_store || m_voiceoverRecording || isTrackLocked(QStringLiteral("audio")))
        return false;
    if (!m_voiceoverFactory)
        return false;
    const QString fileId = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8).toLower();
    const QString relPath = QStringLiteral("media/voiceover/voiceover-%1.m4a").arg(fileId);
    QString absPath;
    const QString pkgPath =
        (m_context && m_context->resources.session) ? m_context->resources.session->packagePath : QString();
    if (!pkgPath.isEmpty()) {
        const QString voDir = QDir(pkgPath).filePath(QStringLiteral("media/voiceover"));
        QDir().mkpath(voDir);
        absPath = QDir(pkgPath).filePath(relPath);
    } else {
        absPath = QDir::temp().filePath(QStringLiteral("dogsc-voiceover-%1.m4a").arg(fileId));
    }
    auto recorder = m_voiceoverFactory();
    QString err;
    if (!recorder || !recorder->start(absPath, &err)) {
        emit errorOccurred(err.isEmpty() ? QStringLiteral("无法启动旁白麦克风录制。") : err);
        return false;
    }
    m_voiceoverRecorder = std::move(recorder);
    m_voiceoverRelPath = relPath;
    m_voiceoverAbsPath = absPath;
    m_voiceoverStartTime = m_playback ? std::max(m_playback->outputTime(), 0.0) : 0.0;
    m_voiceoverDuration = 0.0;
    m_voiceoverStartedMs = QDateTime::currentMSecsSinceEpoch();
    m_voiceoverLivePeaks.clear();
    m_voiceoverRecording = true;
    m_voiceoverStartedPlayback = false;
    setTrackVisible(QStringLiteral("audio"), true);
    if (m_playback && m_playback->canPlay() && !m_playback->isPlaying()) {
        m_playback->play();
        m_voiceoverStartedPlayback = true;
    }
    if (!m_voiceoverTimer) {
        m_voiceoverTimer = new QTimer(this);
        m_voiceoverTimer->setInterval(50);
        connect(m_voiceoverTimer, &QTimer::timeout, this, [this] {
            if (!m_voiceoverRecording || !m_voiceoverRecorder)
                return;
            const double elapsed =
                double(QDateTime::currentMSecsSinceEpoch() - m_voiceoverStartedMs) / 1000.0;
            m_voiceoverDuration = std::max(elapsed, 0.0);
            const double peak = std::clamp(m_voiceoverRecorder->currentPeakLevel(), 0.04, 1.0);
            m_voiceoverLivePeaks.append(peak);
            if (m_voiceoverLivePeaks.size() > 160)
                m_voiceoverLivePeaks.removeFirst();
            emit voiceoverChanged();
        });
    }
    m_voiceoverLivePeaks.append(std::clamp(m_voiceoverRecorder->currentPeakLevel(), 0.04, 1.0));
    m_voiceoverTimer->start();
    emit voiceoverChanged();
    return true;
}

QString EditorTimelineController::stopVoiceoverRecording() {
    if (!m_voiceoverRecording)
        return {};
    if (m_voiceoverTimer)
        m_voiceoverTimer->stop();
    if (m_voiceoverRecorder) {
        m_voiceoverRecorder->stop();
        m_voiceoverRecorder.reset();
    }
    if (m_voiceoverStartedPlayback && m_playback && m_playback->isPlaying())
        m_playback->pause();
    m_voiceoverStartedPlayback = false;
    const double elapsed =
        double(QDateTime::currentMSecsSinceEpoch() - m_voiceoverStartedMs) / 1000.0;
    const double finalDur = std::max({m_voiceoverDuration, elapsed, 0.25});
    const double startTime = m_voiceoverStartTime;
    const QString relPath = m_voiceoverRelPath;
    m_voiceoverRecording = false;
    m_voiceoverDuration = 0.0;
    m_voiceoverLivePeaks.clear();
    m_voiceoverRelPath.clear();
    m_voiceoverAbsPath.clear();
    emit voiceoverChanged();

    if (!m_store)
        return {};
    try {
        auto tl = m_store->project().timeline;
        ProjectMediaAsset asset;
        asset.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        asset.kind = ProjectMediaAsset::Kind::audio;
        asset.name = QStringLiteral("旁白");
        asset.relativePath = relPath;
        asset.duration = finalDur;
        tl.mediaAssets.push_back(asset);

        AudioClip clip;
        clip.name = QStringLiteral("旁白");
        clip.role = QStringLiteral("voiceover");
        clip.sourcePath = relPath;
        clip.timing = OverlayTiming{startTime, finalDur};
        clip.volume = 1.0;
        clip.ducksUnderSpeech = false;
        tl.audioClips.push_back(clip);
        m_store->replaceTimeline(tl, QStringLiteral("录制旁白"));
        setTrackVisible(QStringLiteral("audio"), true);
        selectAudioClip(clip.id);
        emit timelineChanged();
        return clip.id;
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
        return {};
    }
}

void EditorTimelineController::cancelVoiceoverRecording() {
    if (!m_voiceoverRecording)
        return;
    if (m_voiceoverTimer)
        m_voiceoverTimer->stop();
    if (m_voiceoverRecorder) {
        m_voiceoverRecorder->stop();
        m_voiceoverRecorder.reset();
    }
    if (m_voiceoverStartedPlayback && m_playback && m_playback->isPlaying())
        m_playback->pause();
    m_voiceoverStartedPlayback = false;
    if (!m_voiceoverAbsPath.isEmpty()) {
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (!QFileInfo::exists(m_voiceoverAbsPath) || QFile::remove(m_voiceoverAbsPath))
                break;
            QThread::msleep(30u * static_cast<unsigned long>(attempt + 1));
        }
    }
    m_voiceoverRecording = false;
    m_voiceoverDuration = 0.0;
    m_voiceoverLivePeaks.clear();
    m_voiceoverRelPath.clear();
    m_voiceoverAbsPath.clear();
    emit voiceoverChanged();
}

void EditorTimelineController::cancelActiveGesture() {
    if (m_zoomDrag || m_motionDrag || m_overlayDrag || m_audioDrag || m_subtitleDrag ||
        m_cameraSyncDrag) {
        m_zoomDrag.reset();
        m_motionDrag.reset();
        m_overlayDrag.reset();
        m_audioDrag.reset();
        m_subtitleDrag.reset();
        m_cameraSyncDrag.reset();
        m_snap.reset();
        emit snapChanged();
        if (m_store)
            m_store->cancelInteraction();
    }
}

bool EditorTimelineController::showsCameraSyncTrack() const {
    if (!m_store || !hasCameraTrack())
        return false;
    const auto &p = m_store->previewProject();
    return p.media && p.media->camera && !p.media->camera->syncAnchors.isEmpty();
}

QVariantList EditorTimelineController::cameraSyncAnchors() const {
    QVariantList out;
    if (!m_store || !hasCameraTrack())
        return out;
    const auto &p = m_store->previewProject();
    if (!p.media || !p.media->camera || p.media->camera->syncAnchors.isEmpty())
        return out;
    const auto map = currentTimelineMap();
    if (!map)
        return out;
    const auto &anchors = p.media->camera->syncAnchors;
    double maxAbs = 0.25;
    for (const auto &a : anchors)
        maxAbs = std::max(maxAbs, std::abs(a.offset) * 1.25);
    const double displayRange = std::clamp(maxAbs, 0.25, 10.0);

    for (const auto &a : anchors) {
        const auto outTime = map->outputTime(a.sourceTime);
        if (!outTime)
            continue;
        const int ms = int(std::lround(a.offset * 1000.0));
        const QString label = QStringLiteral("%1%2 ms").arg(ms >= 0 ? QStringLiteral("+") : QString{}).arg(ms);
        const double norm = std::clamp(a.offset / std::max(displayRange, 0.001), -1.0, 1.0);
        out.append(QVariantMap{
            {QStringLiteral("id"), a.id},
            {QStringLiteral("sourceTime"), a.sourceTime},
            {QStringLiteral("outputTime"), *outTime},
            {QStringLiteral("offset"), a.offset},
            {QStringLiteral("offsetMs"), ms},
            {QStringLiteral("normalizedY"), norm},
            {QStringLiteral("displayRange"), displayRange},
            {QStringLiteral("label"), label},
            {QStringLiteral("selected"), a.id == m_selectedCameraSyncAnchorId},
        });
    }
    return out;
}

void EditorTimelineController::selectCameraSyncAnchor(const QString &id) {
    if (m_selectedCameraSyncAnchorId == id)
        return;
    m_selectedCameraSyncAnchorId = id;
    emit selectionOrTimeChanged();
    emit timelineChanged();
    if (!id.isEmpty() && m_store && m_playback) {
        const auto &p = m_store->previewProject();
        if (p.media && p.media->camera) {
            const auto map = currentTimelineMap();
            for (const auto &a : p.media->camera->syncAnchors) {
                if (a.id == id && map) {
                    if (const auto t = map->outputTime(a.sourceTime))
                        m_playback->seek(*t, true);
                    break;
                }
            }
        }
    }
}

void EditorTimelineController::addCameraSyncAnchorAtTime(double outputTime, double offsetSeconds) {
    if (!m_store || !hasCameraTrack())
        return;
    const auto map = currentTimelineMap();
    if (!map)
        return;
    const auto srcOpt = map->sourceTime(std::clamp(outputTime, 0.0, duration()));
    if (!srcOpt)
        return;
    RecorderProject next = m_store->project();
    if (!next.media || !next.media->camera)
        return;
    SyncAnchor anchor;
    anchor.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    anchor.sourceTime = *srcOpt;
    anchor.offset = std::clamp(offsetSeconds, -10.0, 10.0);
    next.media->camera->syncAnchors.push_back(anchor);
    next.media->camera->normalize();
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("添加摄像头同步点"));
        m_selectedCameraSyncAnchorId = anchor.id;
        emit visibilityChanged();
        emit timelineChanged();
        emit selectionOrTimeChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

void EditorTimelineController::beginCameraSyncAnchorDrag(const QString &id) {
    if (!m_store)
        return;
    const auto &p = m_store->project();
    if (!p.media || !p.media->camera)
        return;
    double maxAbs = 0.25;
    for (const auto &a : p.media->camera->syncAnchors)
        maxAbs = std::max(maxAbs, std::abs(a.offset) * 1.25);
    for (const auto &a : p.media->camera->syncAnchors) {
        if (a.id == id) {
            m_cameraSyncDrag = CameraSyncDragState{id, a.offset, std::clamp(maxAbs, 0.25, 10.0)};
            m_selectedCameraSyncAnchorId = id;
            m_store->beginInteraction(EditorTool::select,
                                      EditorSelection{EditorSelection::Kind::camera},
                                      EditorInteractionCommandScope::project);
            emit selectionOrTimeChanged();
            return;
        }
    }
}

void EditorTimelineController::updateCameraSyncAnchorDrag(double deltaY, double amplitudePixels) {
    if (!m_store || !m_cameraSyncDrag)
        return;
    const double amp = std::max(amplitudePixels, 4.0);
    const double deltaOffset = (-deltaY / amp) * m_cameraSyncDrag->displayRange;
    const double nextOffset = std::clamp(
        std::round((m_cameraSyncDrag->originOffset + deltaOffset) * 1000.0) / 1000.0, -10.0, 10.0);
    const QString id = m_cameraSyncDrag->id;
    m_store->updateInteraction([id, nextOffset](RecorderProject &p) {
        if (!p.media || !p.media->camera)
            return;
        for (auto &a : p.media->camera->syncAnchors) {
            if (a.id == id) {
                a.offset = nextOffset;
                break;
            }
        }
    });
}

void EditorTimelineController::endCameraSyncAnchorDrag(bool commit) {
    if (!m_store || !m_cameraSyncDrag) {
        m_cameraSyncDrag.reset();
        return;
    }
    m_cameraSyncDrag.reset();
    if (commit) {
        try {
            m_store->commitInteraction(QStringLiteral("调整摄像头同步点"));
        } catch (const std::exception &e) {
            m_store->cancelInteraction();
            emit errorOccurred(QString::fromUtf8(e.what()));
        }
    } else {
        m_store->cancelInteraction();
    }
}

void EditorTimelineController::removeCameraSyncAnchor(const QString &id) {
    if (!m_store)
        return;
    RecorderProject next = m_store->project();
    if (!next.media || !next.media->camera)
        return;
    auto &anchors = next.media->camera->syncAnchors;
    const auto before = anchors.size();
    anchors.erase(std::remove_if(anchors.begin(), anchors.end(),
                                 [&](const SyncAnchor &a) { return a.id == id; }),
                  anchors.end());
    if (anchors.size() == before)
        return;
    try {
        if (const auto cmd = ProjectCommand::replacing(m_store->project(), next))
            m_store->perform(*cmd, QStringLiteral("删除摄像头同步点"));
        if (m_selectedCameraSyncAnchorId == id)
            m_selectedCameraSyncAnchorId.clear();
        emit visibilityChanged();
        emit timelineChanged();
        emit selectionOrTimeChanged();
    } catch (const std::exception &e) {
        emit errorOccurred(QString::fromUtf8(e.what()));
    }
}

// MARK: - Waveforms & Filmstrip

void EditorTimelineController::reloadWaveforms() {
    if (!m_context || !m_mediaSession)
        return;
    const auto inv = m_mediaSession->inventories();
    const auto srcInput = m_context->media.source;
    const auto micInput = m_context->media.microphone;
    const auto srcRange = inv.source.audioTimeRange;
    const auto micRange = inv.microphone.audioTimeRange;
    if (!srcRange && !micRange) {
        m_systemWaveform.reset();
        m_micWaveform.reset();
        ++m_waveformRevision;
        emit waveformChanged();
        return;
    }
    const quint64 gen = ++m_waveformGen;
    const auto analyzer = m_waveformAnalyzer;
    const auto cachedSys = m_systemWaveform;
    const auto cachedMic = m_micWaveform;
    struct Result {
        std::optional<EditorTimelineWaveformData> sys, mic;
    };
    auto *watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, watcher, gen] {
        const auto res = watcher->result();
        watcher->deleteLater();
        if (gen != m_waveformGen)
            return;
        m_systemWaveform = res.sys;
        m_micWaveform = res.mic;
        ++m_waveformRevision;
        emit waveformChanged();
    });
    watcher->setFuture(QtConcurrent::run([srcInput, micInput, srcRange, micRange, cachedSys,
                                          cachedMic, analyzer]() -> Result {
        Result r;
        r.sys = EditorTimelineWaveformLoader::load(srcInput, srcRange, cachedSys, analyzer);
        r.mic = EditorTimelineWaveformLoader::load(micInput, micRange, cachedMic, analyzer);
        return r;
    }));
}

QVector<double> EditorTimelineController::sampleMergedWaveform(double width, double outputStart,
                                                               double outputDuration) const {
    if (!m_store || !m_mediaSession || !m_mediaSession->mediaPlan() || width <= 0.0 ||
        outputDuration <= 0.0)
        return {};
    const auto &project = m_store->previewProject();
    const auto &plan = *m_mediaSession->mediaPlan();
    QVector<TimelineWaveformGainRange> sysGains, micGains;
    for (const auto &seg : plan.timeline.segments()) {
        const auto ov = project.timeline.primarySegmentAudioOverrides.value(seg.id);
        const bool sysMuted = ov.isSystemMuted.value_or(project.audio.isSystemMuted);
        const bool micMuted = ov.isMicrophoneMuted.value_or(project.audio.isMicrophoneMuted);
        const double sysVol = sysMuted ? 0.0 : ov.systemVolume.value_or(project.audio.systemVolume);
        const double micVol =
            micMuted ? 0.0 : ov.microphoneVolume.value_or(project.audio.microphoneVolume);
        sysGains.push_back(TimelineWaveformGainRange(seg.outputStart, seg.outputEnd(), sysVol));
        micGains.push_back(TimelineWaveformGainRange(seg.outputStart, seg.outputEnd(), micVol));
    }
    const auto req = WaveformEnvelopeRequest::merged(
        m_systemWaveform, m_micWaveform, plan.systemAudio, plan.microphone, sysGains, micGains,
        width, outputStart, outputDuration);
    const auto sampled = m_envelopeCache.samples(req);
    return sampled.value_or(QVector<double>{});
}

QHash<qint64, QImage> EditorTimelineController::filmstripFrames(double sourceStart,
                                                                double sourceDuration) const {
    if (!m_mediaSession)
        return {};
    return m_mediaSession->filmstripCachedFrames(sourceStart, sourceDuration);
}

QSizeF EditorTimelineController::sourceDisplaySize() const {
    if (m_mediaSession) {
        const auto s = m_mediaSession->sourceDisplaySize();
        if (s.width() > 0 && s.height() > 0)
            return s;
    }
    return QSizeF(1920.0, 1080.0);
}

void EditorTimelineController::requestFilmstripTiles(double sourceStart, double sourceDuration,
                                                     QSizeF clipSize, double visibleLower,
                                                     double visibleUpper) {
    if (!m_mediaSession || sourceDuration <= 0.0 || clipSize.width() <= 0.0 || clipSize.height() <= 0.0)
        return;
    const QSizeF displaySize = sourceDisplaySize();
    const bool isHighRes = displaySize.width() >= 3840.0;
    // Never let background 4K/8K filmstrip decoders contend with live 60fps NVDEC playback.
    if (isHighRes && m_playback && m_playback->isPlaying())
        return;
    const auto tiles = TimelineFilmstrip::visibleTiles(
        clipSize, sourceStart, sourceDuration, visibleLower, visibleUpper, displaySize);
    const auto order = TimelineFilmstrip::loadOrder(tiles, visibleLower, visibleUpper);
    const auto cached = m_mediaSession->filmstripCachedFrames(sourceStart, sourceDuration);
    const int batchLimit = isHighRes ? 2 : 6;
    int launched = 0;
    for (const auto &sample : order.samples) {
        if (cached.contains(sample.timeValue) || m_inflightFilmstripTimes.contains(sample.timeValue) ||
            m_failedFilmstripTimes.contains(sample.timeValue))
            continue;
        if (launched >= batchLimit)
            break;
        ++launched;
        const qint64 key = sample.timeValue;
        m_inflightFilmstripTimes.insert(key);
        auto *watcher = new QFutureWatcher<std::optional<QImage>>(this);
        connect(watcher, &QFutureWatcher<std::optional<QImage>>::finished, this,
                [this, watcher, key] {
                    const auto result = watcher->result();
                    watcher->deleteLater();
                    m_inflightFilmstripTimes.remove(key);
                    if (!result || result->isNull())
                        m_failedFilmstripTimes.insert(key);
                    ++m_filmstripRevision;
                    emit filmstripChanged();
                });
        watcher->setFuture(m_mediaSession->filmstripThumbnail(double(sample.timeValue) / 600.0,
                                                              double(sample.toleranceValue) / 600.0));
    }
}

QVector<float> EditorTimelineController::mergedWaveformPeaks() const {
    const double dur = duration();
    if (dur <= 0.0)
        return {};
    const double width = std::clamp(dur * 20.0, 64.0, 2400.0);
    const QVector<double> merged = sampleMergedWaveform(width, 0.0, dur);
    QVector<float> out;
    out.reserve(merged.size());
    for (double v : merged)
        out.append(static_cast<float>(std::clamp(v, 0.0, 1.0)));
    return out;
}

void EditorTimelineController::showAgentTimelineFeedback(double inspectionTime,
                                                         const QString &activityLabel,
                                                         const QVariantList &inkRanges,
                                                         int autoClearMs) {
    m_agentTimelineActive = true;
    m_agentInspectionTime = inspectionTime;
    m_agentActivityLabel = activityLabel;
    m_agentInkRanges = inkRanges;
    if (m_agentFeedbackTimer) {
        m_agentFeedbackTimer->stop();
        if (autoClearMs > 0)
            m_agentFeedbackTimer->start(autoClearMs);
    }
    emit agentFeedbackChanged();
}

void EditorTimelineController::clearAgentTimelineFeedback() {
    if (m_agentFeedbackTimer)
        m_agentFeedbackTimer->stop();
    if (!m_agentTimelineActive && m_agentInspectionTime < 0.0 && m_agentActivityLabel.isEmpty() &&
        m_agentInkRanges.isEmpty()) {
        return;
    }
    m_agentTimelineActive = false;
    m_agentInspectionTime = -1.0;
    m_agentActivityLabel.clear();
    m_agentInkRanges.clear();
    emit agentFeedbackChanged();
}

// MARK: - Selective Timeline Pre-Render Cache

QVariantList EditorTimelineController::preRenderRanges() const {
    QVariantList out;
    const auto ranges = m_previewCache.rangesForProject();
    out.reserve(ranges.size());
    for (const auto &r : ranges) {
        QVariantMap m;
        m.insert(QStringLiteral("startTime"), r.startTime);
        m.insert(QStringLiteral("endTime"), r.endTime);
        m.insert(QStringLiteral("ready"), r.ready);
        m.insert(QStringLiteral("progress"), r.progress);
        out.push_back(m);
    }
    return out;
}

bool EditorTimelineController::preRenderingActive() const {
    return m_previewCache.hasInProgressRange();
}

bool EditorTimelineController::preRenderRange(double startTime, double endTime) {
    if (!m_store)
        return false;
    const double dur = duration();
    if (dur <= 0.0)
        return false;
    const double s = std::clamp(std::min(startTime, endTime), 0.0, dur);
    const double e = std::clamp(std::max(startTime, endTime), s, dur);
    if (e - s < 0.05)
        return false;
    const auto &project = m_store->previewProject();
    const QString fp = TimelinePreviewCache::computeRangeFingerprint(project, s, e);
    const QString projectTag =
        (m_context && m_context->resources.session)
            ? PreparedVideoCache::projectTagForPackage(m_context->resources.session->packagePath)
            : QString{};
    m_previewCache.beginRange(s, e, fp, 0.25);
    emit preRenderChanged();
    // Warm key preview thumbnails / scene digest across the selected interval,
    // then mark the range ready without downgrading authored export quality.
    if (m_mediaSession) {
        const int samples = std::clamp(int(std::ceil((e - s) * 2.0)), 1, 12);
        for (int i = 0; i < samples; ++i) {
            const double t = s + (e - s) * (double(i) / double(samples));
            if (const auto map = currentTimelineMap()) {
                if (const auto src = map->sourceTime(t))
                    (void)m_mediaSession->filmstripThumbnail(*src, 0.25);
            }
        }
    }
    m_previewCache.markRangeReady(s, e, fp, projectTag);
    emit preRenderChanged();
    return true;
}

int EditorTimelineController::preRenderSelectedClips() {
    if (!m_store)
        return 0;
    QVector<EditorSelection> targets = m_multiSelection;
    if (targets.isEmpty() && m_store->selection())
        targets.push_back(*m_store->selection());
    if (targets.isEmpty())
        return 0;
    const auto &tl = m_store->previewProject().timeline;
    const auto map = currentTimelineMap();
    int count = 0;
    for (const auto &sel : targets) {
        double s = -1.0, e = -1.0;
        switch (sel.kind) {
        case EditorSelection::Kind::primarySegment:
            if (map) {
                for (const auto &seg : map->segments()) {
                    if (seg.id == sel.id) {
                        s = seg.outputStart;
                        e = seg.outputEnd();
                        break;
                    }
                }
            }
            break;
        case EditorSelection::Kind::zoom:
            for (const auto &z : tl.zoomClips)
                if (z.id == sel.id) { s = z.startTime; e = z.effectEndTime(); break; }
            break;
        case EditorSelection::Kind::screenMotion:
            for (const auto &m : tl.screenMotionClips)
                if (m.id == sel.id) { s = m.timing.startTime; e = m.timing.effectEndTime(); break; }
            break;
        case EditorSelection::Kind::cameraMotion:
            for (const auto &m : tl.cameraMotionClips)
                if (m.id == sel.id) { s = m.timing.startTime; e = m.timing.effectEndTime(); break; }
            break;
        case EditorSelection::Kind::mosaic:
            for (const auto &m : tl.mosaicClips)
                if (m.id == sel.id) { s = m.timing.startTime; e = m.timing.endTime(); break; }
            break;
        case EditorSelection::Kind::sticker:
            for (const auto &st : tl.stickerClips)
                if (st.id == sel.id) { s = st.timing.startTime; e = st.timing.endTime(); break; }
            break;
        case EditorSelection::Kind::videoClip:
            for (const auto &vc : tl.videoClips)
                if (vc.id == sel.id) { s = vc.timing.startTime; e = vc.timing.endTime(); break; }
            break;
        case EditorSelection::Kind::animation:
            for (const auto &ac : tl.animationClips)
                if (ac.id == sel.id) { s = ac.timing.startTime; e = ac.timing.endTime(); break; }
            break;
        case EditorSelection::Kind::subtitle:
            for (const auto &sc : tl.subtitleCues)
                if (sc.id == sel.id) { s = sc.timing.startTime; e = sc.timing.endTime(); break; }
            break;
        case EditorSelection::Kind::audioClip:
            for (const auto &ac : tl.audioClips)
                if (ac.id == sel.id) { s = ac.timing.startTime; e = ac.timing.endTime(); break; }
            break;
        default:
            break;
        }
        if (s >= 0.0 && e > s && preRenderRange(s, e))
            ++count;
    }
    return count;
}

bool EditorTimelineController::preRenderMarkerRange(const QString &markerId) {
    if (markerId.isEmpty())
        return false;
    for (const QVariant &v : recordingMarkers()) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("id")).toString() == markerId) {
            const double s = m.value(QStringLiteral("outputTime")).toDouble();
            const double e = m.value(QStringLiteral("endTime")).toDouble();
            if (e > s + 0.05)
                return preRenderRange(s, e);
            return preRenderRange(std::max(0.0, s - 1.0), std::min(duration(), s + 1.0));
        }
    }
    return false;
}

void EditorTimelineController::clearPreRenderCache() {
    m_previewCache.clear();
    emit preRenderChanged();
}

} // namespace dogsc
