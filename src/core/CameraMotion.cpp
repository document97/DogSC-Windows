#include "CameraMotion.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
bool valid(const TransitionTiming &t) {
    return std::isfinite(t.startTime) && std::isfinite(t.duration) && t.duration > 0;
}
CameraMotionSample resolve(const CameraMotionState &state, double cameraAspect,
                           double canvasAspect) {
    double aspect = 1, corner = .5 * state.roundness, fullscreen = 0;
    if (state.layout.fullscreen) {
        aspect = std::max(canvasAspect, .01);
        corner = 0;
        fullscreen = 1;
    } else
        switch (state.layout.shape) {
        case CameraShape::square:
            break;
        case CameraShape::circle:
            corner = .5;
            break;
        case CameraShape::horizontal:
            aspect = 1.5;
            break;
        case CameraShape::vertical:
            aspect = .72;
            break;
        case CameraShape::original:
            aspect = std::max(cameraAspect, .01);
            break;
        }
    return {state.position, state.size, aspect, corner, fullscreen, state.opacity};
}
CameraMotionSample transition(CameraMotionSample from, CameraMotionSample to, double progress) {
    const double t = std::clamp(progress, 0.0, 1.0);
    auto mix = [t](double a, double b) { return a + (b - a) * t; };
    // Hidden cameras fade at their existing/target geometry, rather than travelling invisibly.
    if (to.opacity < .01) {
        from.opacity = mix(from.opacity, 0);
        return from;
    }
    if (from.opacity < .01) {
        to.opacity = mix(0, to.opacity);
        return to;
    }
    return {{mix(from.position.x, to.position.x), mix(from.position.y, to.position.y)},
            mix(from.size, to.size),
            mix(from.aspectRatio, to.aspectRatio),
            mix(from.cornerFraction, to.cornerFraction),
            mix(from.fullscreenProgress, to.fullscreenProgress),
            mix(from.opacity, to.opacity)};
}
CameraMotionSample entering(const CameraMotionClip &clip, CameraMotionSample from,
                            CameraMotionSample target, double time, const MotionStyle &motion) {
    const auto &t = clip.timing;
    const double lead = std::min(t.leadInDuration, t.duration);
    if (lead <= .0001)
        return target;
    const double local = std::min((time - t.startTime) / lead, 1.0);
    const double linear = t.leadInProgressOffset + (1 - t.leadInProgressOffset) * local;
    return transition(from, target, zoomEasedProgress(linear, t.easing, t.customCurve, motion));
}
} // namespace
CameraMotionTrack::CameraMotionTrack(QVector<CameraMotionClip> clips) : m_clips(std::move(clips)) {
    // Repair the same order as TimelineTrackOrdering: start time then canonical UUID.
    const auto ordered = [](const CameraMotionClip &a, const CameraMotionClip &b) {
        return a.timing.startTime == b.timing.startTime ? a.id.toUpper() < b.id.toUpper()
                                                        : a.timing.startTime < b.timing.startTime;
    };
    if (!std::is_sorted(m_clips.cbegin(), m_clips.cend(), ordered))
        std::stable_sort(m_clips.begin(), m_clips.end(), ordered);
    m_indexed = std::all_of(m_clips.cbegin(), m_clips.cend(),
                            [](const auto &c) { return valid(c.timing); });
    for (qsizetype i = 1; i < m_clips.size() && m_indexed; ++i) {
        const auto &p = m_clips[i - 1].timing, &n = m_clips[i].timing;
        const bool touches = n.startTime - p.endTime() <= zoomAdjacencyTolerance;
        const bool clears = n.startTime >= p.effectEndTime() - .0001;
        m_indexed = n.startTime >= p.endTime() - .0001 && (touches || clears);
    }
}
bool CameraMotionTrack::touchesNext(qsizetype i) const {
    return i + 1 < m_clips.size() &&
           std::abs(m_clips[i + 1].timing.startTime - m_clips[i].timing.endTime()) <=
               zoomAdjacencyTolerance;
}
std::optional<CameraMotionSample>
CameraMotionTrack::returnFalloff(qsizetype i, const CameraMotionSample &base, double time,
                                 double cameraAspect, double canvasAspect,
                                 const MotionStyle &motion) const {
    const auto &c = m_clips[i];
    const auto &t = c.timing;
    if (t.returnDuration <= .0001 || touchesNext(i) || !(time <= t.effectEndTime()))
        return std::nullopt;
    const double local = std::clamp((time - t.endTime()) / t.returnDuration, 0.0, 1.0);
    const double linear = t.returnProgressOffset + (1 - t.returnProgressOffset) * local;
    return transition(resolve(c.target, cameraAspect, canvasAspect), base,
                      zoomEasedProgress(linear, t.easing, t.customCurve, motion));
}
CameraMotionSample CameraMotionTrack::sample(double time, const CameraMotionState &base,
                                             double cameraAspect, double canvasAspect,
                                             const MotionStyle &motion) const {
    const auto resolved = resolve(base, cameraAspect, canvasAspect);
    if (!m_indexed || !std::isfinite(time))
        return scanningSample(time, resolved, cameraAspect, canvasAspect, motion);
    const auto upper =
        std::upper_bound(m_clips.cbegin(), m_clips.cend(), time,
                         [](double t, const auto &c) { return t < c.timing.startTime; });
    if (upper == m_clips.cbegin())
        return resolved;
    const qsizetype i = upper - m_clips.cbegin() - 1;
    const auto &c = m_clips[i];
    const auto target = resolve(c.target, cameraAspect, canvasAspect);
    if (time < c.timing.endTime()) {
        auto inherited = resolved;
        if (i > 0) {
            const auto &p = m_clips[i - 1];
            const bool touches =
                std::abs(p.timing.endTime() - c.timing.startTime) <= zoomAdjacencyTolerance;
            if (touches || p.timing.returnDuration <= .0001)
                inherited = resolve(p.target, cameraAspect, canvasAspect);
        }
        return entering(c, inherited, target, time, motion);
    }
    if (touchesNext(i))
        return target;
    if (auto falling = returnFalloff(i, resolved, time, cameraAspect, canvasAspect, motion))
        return *falling;
    return c.timing.returnDuration > .0001 ? resolved : target;
}
CameraMotionSample CameraMotionTrack::scanningSample(double time, const CameraMotionSample &base,
                                                     double cameraAspect, double canvasAspect,
                                                     const MotionStyle &motion) const {
    auto inherited = base;
    std::optional<qsizetype> previous;
    for (qsizetype i = 0; i < m_clips.size(); ++i) {
        const auto &c = m_clips[i];
        if (!valid(c.timing))
            continue;
        if (time < c.timing.startTime) {
            if (previous)
                if (auto falling =
                        returnFalloff(*previous, base, time, cameraAspect, canvasAspect, motion))
                    return *falling;
            return inherited;
        }
        const auto target = resolve(c.target, cameraAspect, canvasAspect);
        if (time < c.timing.endTime())
            return entering(c, inherited, target, time, motion);
        inherited = !touchesNext(i) && c.timing.returnDuration > .0001 ? base : target;
        previous = i;
    }
    if (previous) {
        if (auto falling = returnFalloff(*previous, base, time, cameraAspect, canvasAspect, motion))
            return *falling;
        if (m_clips[*previous].timing.returnDuration > .0001)
            return base;
    }
    return inherited;
}
} // namespace dogsc
