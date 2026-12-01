#include "ProjectPointerTrack.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
constexpr double endpointEpsilon = 1.0 / 10000, cutBridgeDuration = .28;
bool click(const PointerEvent &e) {
    return e.kind == "leftClick" || e.kind == "rightClick";
}
CompositionPoint point(QPointF p) {
    return {p.x(), p.y()};
}
CompositionPoint mix(CompositionPoint a, CompositionPoint b, double t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}
std::optional<CompositionPoint> rawPosition(double time, const QVector<PointerEvent> &events) {
    if (events.isEmpty())
        return std::nullopt;
    if (time <= events.front().time)
        return point(events.front().location);
    if (!(time < events.back().time))
        return point(events.back().location);
    const auto upper = std::upper_bound(events.cbegin(), events.cend(), time,
                                        [](double t, const auto &e) { return t < e.time; });
    const auto &b = *upper, &a = *(upper - 1);
    const double duration = std::max(b.time - a.time, std::numeric_limits<double>::denorm_min());
    return mix(point(a.location), point(b.location),
               std::clamp((time - a.time) / duration, 0.0, 1.0));
}
} // namespace
ProjectPointerTrack::ProjectPointerTrack(const TimelineMap &map, QVector<PointerEvent> sourceEvents)
    : m_cache(std::make_shared<BoundedCache<CameraKey, QVector<CameraSample>>>(4)) {
    QSet<QString> discontinuities;
    const auto &resolved = map.segments();
    for (qsizetype i = 0; i < resolved.size(); ++i) {
        const double previousEnd = i > 0 ? resolved[i - 1].sourceEnd() : 0;
        if (std::abs(resolved[i].sourceStart - previousEnd) > endpointEpsilon)
            discontinuities.insert(resolved[i].id);
    }
    for (auto &g : map.mapPointerEvents(std::move(sourceEvents))) {
        PointerTrack track(std::move(g.events));
        std::optional<double> first;
        for (const auto &e : track.events())
            if (e.time >= g.outputStart && click(e)) {
                first = e.time;
                break;
            }
        m_segments.push_back({g.segmentId,
                              {g.outputStart, g.outputDuration},
                              std::move(track),
                              first,
                              discontinuities.contains(g.segmentId)});
    }
    std::optional<QPointF> previous;
    std::optional<double> previousEnd;
    for (const auto &s : m_segments) {
        if (previousEnd && s.outputRange.start > *previousEnd + endpointEpsilon)
            previous.reset();
        for (const auto &e : s.track.events())
            if (e.time >= s.outputRange.start) {
                const bool moved = !previous ||
                                   std::abs(previous->x() - e.location.x()) > .000001 ||
                                   std::abs(previous->y() - e.location.y()) > .000001;
                if (moved || e.kind != "move")
                    m_activity.push_back(e.time);
                previous = e.location;
            }
        previousEnd = s.outputRange.end();
    }
}
std::optional<qsizetype> ProjectPointerTrack::segmentIndex(double time) const {
    if (!std::isfinite(time) || time < 0)
        return std::nullopt;
    const auto candidate =
        std::upper_bound(m_segments.cbegin(), m_segments.cend(), time,
                         [](double t, const auto &s) { return t < s.outputRange.end(); });
    if (candidate == m_segments.cend() || time < candidate->outputRange.start)
        return std::nullopt;
    return candidate - m_segments.cbegin();
}
void ProjectPointerTrack::prewarmCursorSpring(const MotionStyle &motion,
                                              const std::function<bool()> &cancelled) const {
    if (motion.cursor != CursorMotionStyle::smooth)
        return;
    for (const auto &s : m_segments) {
        if (cancelled())
            return;
        s.track.prewarmCursorSpring(motion, cancelled);
    }
}
bool ProjectPointerTrack::automaticEntryStartsAfterCut(const ZoomClip &clip) const {
    if (clip.origin != ZoomOrigin::automatic)
        return false;
    const auto i = segmentIndex(clip.startTime);
    if (!i)
        return false;
    const auto &s = m_segments[*i];
    return s.startsAfterSourceDiscontinuity &&
           std::abs(s.outputRange.start - clip.startTime) <= endpointEpsilon;
}
PointerTrackEvaluation
ProjectPointerTrack::evaluation(double time, const MotionStyle &motion, const CursorStyle &style,
                                std::optional<ZoomClip> automaticEntry) const {
    const auto i = segmentIndex(time);
    if (!i)
        return {};
    const auto &s = m_segments[*i];
    auto segmentStyle = style;
    segmentStyle.hideWhenIdle = false;
    auto current = s.track.evaluation(time, motion, segmentStyle);
    if (style.hideWhenIdle) {
        const auto upper = std::upper_bound(m_activity.cbegin(), m_activity.cend(), time);
        if (upper != m_activity.cbegin() && time - *(upper - 1) > style.idleDelay)
            current.cursor.reset();
    }
    if (automaticEntry && automaticEntryStartsAfterCut(*automaticEntry) &&
        std::abs(automaticEntry->startTime - s.outputRange.start) <= endpointEpsilon)
        return current;
    if (*i > 0)
        if (auto p = cutBridge(time, *i, motion, style)) {
            current.position = *p;
            if (current.cursor)
                current.cursor->location = *p;
        }
    return current;
}
std::optional<QPointF> ProjectPointerTrack::cutBridge(double time, qsizetype i,
                                                      const MotionStyle &motion,
                                                      const CursorStyle &style) const {
    const auto &s = m_segments[i];
    const double start = s.outputRange.start;
    if (time < start)
        return std::nullopt;
    const double untilClick =
        s.firstClickTime ? std::max(*s.firstClickTime - start, 0.0) : cutBridgeDuration;
    const double duration = std::min({cutBridgeDuration, untilClick, s.outputRange.duration});
    if (duration <= endpointEpsilon || time >= start + duration)
        return std::nullopt;
    const auto &p = m_segments[i - 1];
    const double previousTime =
        std::max(p.outputRange.start, p.outputRange.end() - endpointEpsilon);
    const auto from = p.track.evaluation(previousTime, motion, style).position,
               to = s.track.evaluation(start + duration, motion, style).position;
    if (!from || !to)
        return std::nullopt;
    const double linear = std::clamp((time - start) / duration, 0.0, 1.0);
    const double eased = linear * linear * linear * (linear * (linear * 6 - 15) + 10);
    return *from + (*to - *from) * eased;
}
CompositionPoint ProjectPointerTrack::automaticEntryFocus(const ZoomClip &clip,
                                                          CompositionPoint fallback) const {
    if (!(clip.enterProgressOffset <= endpointEpsilon || automaticEntryStartsAfterCut(clip)))
        return fallback;
    const auto i = segmentIndex(clip.startTime);
    if (!i)
        return fallback;
    const auto &s = m_segments[*i];
    const double end =
        std::min(clip.startTime + std::min(std::max(clip.enterDuration, 0.0), clip.duration()),
                 s.outputRange.end());
    for (const auto &e : s.track.eventsInRange(clip.startTime, end))
        if (e.time < s.outputRange.end() && click(e))
            return constrainedPoint(point(e.location), 0);
    const auto p = rawPosition(clip.startTime, s.track.events());
    return p ? constrainedPoint(*p, 0) : fallback;
}
QVector<PointerEvent> ProjectPointerTrack::events(double start, double end) const {
    QVector<PointerEvent> result;
    for (const auto &s : m_segments)
        result.append(s.track.eventsInRange(start, end));
    return result;
}
QVector<ProjectPointerTrack::CameraSample>
ProjectPointerTrack::makeCameraSamples(const ZoomClip &clip, CompositionPoint base,
                                       const MotionStyle &motion) const {
    constexpr double interval = 1.0 / 120;
    const double visibleHalf = 1 / (2 * std::max(clip.scale, 1.0)),
                 restHalf = std::max(visibleHalf - 2 * visibleHalf * .22, .01),
                 followStart = std::min(
                     clip.startTime + std::min(std::max(clip.enterDuration, 0.0), clip.duration()),
                     clip.endTime),
                 mass = std::max(motion.screenSpringMass, .01),
                 stiffness = std::max(motion.screenSpringStiffness, .01),
                 damping = std::max(motion.screenSpringDamping, .01);
    auto position = base, target = base;
    double vx = 0, vy = 0, time = clip.startTime;
    const auto clipEvents = events(clip.startTime, clip.endTime);
    QVector<CameraSample> result{{time, position}};
    while (time < clip.endTime) {
        const double next = std::min(time + interval, clip.endTime);
        // Guard against a caller time so large adding one interval cannot advance.
        if (!(next > time))
            break;
        if (next >= followStart)
            if (auto cursor = rawPosition(next, clipEvents)) {
                if (cursor->x < target.x - restHalf || cursor->x > target.x + restHalf)
                    target.x = cursor->x;
                if (cursor->y < target.y - restHalf || cursor->y > target.y + restHalf)
                    target.y = cursor->y;
                target = constrainedPoint(target, 0);
            }
        const double dt = std::max(next - time, 0.0);
        vx += (stiffness * (target.x - position.x) - damping * vx) / mass * dt;
        vy += (stiffness * (target.y - position.y) - damping * vy) / mass * dt;
        position = constrainedPoint({position.x + vx * dt, position.y + vy * dt}, 0);
        time = next;
        result.push_back({time, position});
    }
    return result;
}
CompositionPoint ProjectPointerTrack::automaticCameraFocus(double time, const ZoomClip &clip,
                                                           const MotionStyle &motion) const {
    const auto base = constrainedPoint(clip.focus, 0);
    if (clip.origin != ZoomOrigin::automatic || !std::isfinite(time) ||
        !(clip.endTime > clip.startTime))
        return base;
    const CameraKey key{clip.id,
                        clip.startTime,
                        clip.endTime,
                        clip.scale,
                        base.x,
                        base.y,
                        clip.enterDuration,
                        clip.enterProgressOffset,
                        static_cast<int>(motion.screen),
                        motion.screenSpringMass,
                        motion.screenSpringStiffness,
                        motion.screenSpringDamping};
    const auto samples = m_cache->value(
        key, [&] { return makeCameraSamples(clip, automaticEntryFocus(clip, base), motion); });
    const double bounded = std::clamp(time, clip.startTime, clip.endTime);
    if (samples.isEmpty())
        return base;
    if (!(bounded > samples.front().time))
        return samples.front().focus;
    if (!(bounded < samples.back().time))
        return samples.back().focus;
    const auto upper = std::upper_bound(samples.cbegin(), samples.cend(), bounded,
                                        [](double t, const auto &s) { return t < s.time; });
    const auto &b = *upper, &a = *(upper - 1);
    const double duration = std::max(b.time - a.time, std::numeric_limits<double>::denorm_min());
    return mix(a.focus, b.focus, std::clamp((bounded - a.time) / duration, 0.0, 1.0));
}
} // namespace dogsc
