#include "ProjectPointerTrack.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
constexpr double endpointEpsilon = 1.0 / 10000.0, minCutBridgeDuration = 0.28,
                 maxCutBridgeDuration = 0.44, bridgeVelocityStep = 1.0 / 60.0,
                 preCutClickClearance = 0.04;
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
    m_mappedGroups = map.mapPointerEvents(std::move(sourceEvents));
    m_keyboardMarkers = buildKeyboardMarkers(m_mappedGroups);
    for (const auto &g : m_mappedGroups) {
        QVector<PointerEvent> pointerOnly;
        pointerOnly.reserve(g.events.size());
        for (const auto &e : g.events) {
            if (e.kind != QLatin1String("key_typing") && e.kind != QLatin1String("key_shortcut"))
                pointerOnly.push_back(e);
        }
        PointerTrack track(std::move(pointerOnly));
        std::optional<double> first, last;
        const double segEnd = g.outputStart + g.outputDuration;
        for (const auto &e : track.events()) {
            if (click(e)) {
                if (!first && e.time >= g.outputStart)
                    first = e.time;
                if (e.time < segEnd)
                    last = e.time;
            }
        }
        m_segments.push_back({g.segmentId,
                              {g.outputStart, g.outputDuration},
                              std::move(track),
                              first,
                              last,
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
    const double offset =
        std::isfinite(style.timeOffset) ? std::clamp(style.timeOffset, -0.5, 0.5) : 0.0;
    const double sampledTime = std::max(0.0, time + offset);
    const auto i = segmentIndex(sampledTime);
    if (!i)
        return {};
    const auto &s = m_segments[*i];
    auto segmentStyle = style;
    segmentStyle.hideWhenIdle = false;
    auto current = s.track.evaluation(sampledTime, motion, segmentStyle);
    if (style.hideWhenIdle) {
        const auto upper = std::upper_bound(m_activity.cbegin(), m_activity.cend(), sampledTime);
        if (upper != m_activity.cbegin() && sampledTime - *(upper - 1) > style.idleDelay)
            current.cursor.reset();
    }
    // Only skip the cut bridge when a standalone automatic zoom hard-cuts
    // its viewport instantaneously (enterDuration <= 0.001).
    if (automaticEntry && automaticEntry->enterDuration <= 0.001 &&
        automaticEntryStartsAfterCut(*automaticEntry) &&
        std::abs(automaticEntry->startTime - s.outputRange.start) <= endpointEpsilon)
        return current;
    std::optional<QPointF> bridged;
    if (*i > 0)
        bridged = cutBridge(time, *i, motion, segmentStyle);
    if (!bridged && *i + 1 < m_segments.size())
        bridged = cutBridge(time, *i + 1, motion, segmentStyle);
    if (bridged) {
        current.position = *bridged;
        if (current.cursor)
            current.cursor->location = *bridged;
    }
    return current;
}
namespace {
QPointF clampedHermiteTangent(const QPointF &endpoint, double endpointTime, double referenceTime,
                              bool isIncoming, const PointerTrack &track,
                              const MotionStyle &motion, const CursorStyle &style,
                              double bridgeDuration, double chordX, double chordY,
                              double chordLength) {
    const double dt = std::abs(endpointTime - referenceTime);
    if (dt <= endpointEpsilon)
        return {0.0, 0.0};
    const auto reference = track.evaluation(referenceTime, motion, style).position;
    if (!reference)
        return {0.0, 0.0};
    const double vx = isIncoming ? (endpoint.x() - reference->x()) / dt
                                 : (reference->x() - endpoint.x()) / dt;
    const double vy = isIncoming ? (endpoint.y() - reference->y()) / dt
                                 : (reference->y() - endpoint.y()) / dt;
    double tx = vx * bridgeDuration;
    double ty = vy * bridgeDuration;
    const double length = std::hypot(tx, ty);
    if (length <= 0.000001)
        return {0.0, 0.0};
    const double alignment =
        chordLength > 0.0001 ? (tx * chordX + ty * chordY) / (length * chordLength) : 0.0;
    const double alignRatio = std::clamp((alignment + 1.0) * 0.5, 0.0, 1.0);
    const double maxScale = 1.2 + 1.2 * alignRatio;
    const double maxTangent = std::clamp(chordLength * maxScale, 0.04, 0.72);
    if (length > maxTangent) {
        const double factor = maxTangent / length;
        tx *= factor;
        ty *= factor;
    }
    return {tx, ty};
}
} // namespace
std::optional<QPointF> ProjectPointerTrack::cutBridge(double time, qsizetype seamIndex,
                                                      const MotionStyle &motion,
                                                      const CursorStyle &style) const {
    if (seamIndex <= 0 || seamIndex >= m_segments.size())
        return std::nullopt;
    const auto &previous = m_segments[seamIndex - 1];
    const auto &next = m_segments[seamIndex];
    const double cutTime = next.outputRange.start;
    if (std::abs(previous.outputRange.end() - cutTime) > endpointEpsilon)
        return std::nullopt;

    // Fast O(1) distance-from-seam rejection for frames away from cut boundaries.
    if (time >= cutTime) {
        if (time - cutTime >= maxCutBridgeDuration)
            return std::nullopt;
    } else {
        if (cutTime - time >= maxCutBridgeDuration)
            return std::nullopt;
        const double postCap = seamIndex + 1 < m_segments.size()
                                   ? next.outputRange.duration * 0.55
                                   : next.outputRange.duration;
        const double availableAfterCut =
            std::min(next.firstClickTime ? std::max(*next.firstClickTime - cutTime, 0.0) : postCap,
                     postCap);
        if (availableAfterCut >= maxCutBridgeDuration)
            return std::nullopt;
    }

    const double previousEndTime = std::max(previous.outputRange.start, cutTime - endpointEpsilon);
    const auto rawFrom = previous.track.evaluation(previousEndTime, motion, style).position;
    const auto rawNextStart = next.track.evaluation(cutTime, motion, style).position;
    if (!rawFrom || !rawNextStart)
        return std::nullopt;

    const double jumpDistance =
        std::hypot(rawNextStart->x() - rawFrom->x(), rawNextStart->y() - rawFrom->y());
    const double distanceFactor = std::clamp((jumpDistance - 0.10) / 0.45, 0.0, 1.0);
    const double targetDuration =
        minCutBridgeDuration + (maxCutBridgeDuration - minCutBridgeDuration) * distanceFactor;

    const double postCap = seamIndex + 1 < m_segments.size() ? next.outputRange.duration * 0.55
                                                             : next.outputRange.duration;
    const std::optional<double> availableUntilClick =
        next.firstClickTime ? std::optional(std::max(*next.firstClickTime - cutTime, 0.0))
                            : std::nullopt;
    const double postDuration =
        std::min(targetDuration, std::min(availableUntilClick.value_or(postCap), postCap));

    const double shortfall = std::max(targetDuration - postDuration, 0.0);
    double preDuration = 0.0;
    if (shortfall > endpointEpsilon) {
        const double preCap = previous.outputRange.duration * 0.45;
        const double availableAfterLastClick =
            previous.lastClickTime
                ? std::max(cutTime - (*previous.lastClickTime + preCutClickClearance), 0.0)
                : preCap;
        preDuration = std::min(shortfall, std::min(availableAfterLastClick, preCap));
    }

    const double bridgeStart = cutTime - preDuration;
    const double bridgeEnd = cutTime + postDuration;
    const double totalDuration = bridgeEnd - bridgeStart;
    if (totalDuration <= endpointEpsilon || time < bridgeStart || time >= bridgeEnd)
        return std::nullopt;

    const double fromTime = std::max(previous.outputRange.start, bridgeStart - endpointEpsilon);
    QPointF from = *rawFrom;
    if (preDuration > endpointEpsilon) {
        const auto prePos = previous.track.evaluation(fromTime, motion, style).position;
        if (!prePos)
            return std::nullopt;
        from = *prePos;
    }
    const double toTime = std::min(next.outputRange.end() - endpointEpsilon, bridgeEnd);
    const auto to = next.track.evaluation(toTime, motion, style).position;
    if (!to)
        return std::nullopt;

    // Velocity-continuous cubic Hermite spline across [bridgeStart, bridgeEnd].
    const double chordX = to->x() - from.x();
    const double chordY = to->y() - from.y();
    const double chordLength = std::hypot(chordX, chordY);
    const QPointF incomingTangent = clampedHermiteTangent(
        from, fromTime, std::max(previous.outputRange.start, fromTime - bridgeVelocityStep), true,
        previous.track, motion, style, totalDuration, chordX, chordY, chordLength);
    const bool landsOnClick =
        availableUntilClick && postDuration >= *availableUntilClick - endpointEpsilon;
    const QPointF outgoingTangent =
        landsOnClick
            ? QPointF(0.0, 0.0)
            : clampedHermiteTangent(
                  *to, toTime,
                  std::min(next.outputRange.end() - endpointEpsilon, toTime + bridgeVelocityStep),
                  false, next.track, motion, style, totalDuration, chordX, chordY, chordLength);

    const double u = std::clamp((time - bridgeStart) / totalDuration, 0.0, 1.0);
    const double u2 = u * u;
    const double u3 = u2 * u;
    const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0;
    const double h10 = u3 - 2.0 * u2 + u;
    const double h01 = -2.0 * u3 + 3.0 * u2;
    const double h11 = u3 - u2;
    return QPointF(
        std::clamp(h00 * from.x() + h10 * incomingTangent.x() + h01 * to->x() +
                       h11 * outgoingTangent.x(),
                   0.0, 1.0),
        std::clamp(h00 * from.y() + h10 * incomingTangent.y() + h01 * to->y() +
                       h11 * outgoingTangent.y(),
                   0.0, 1.0));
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
