#include "MediaTimeline.h"
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
double nonnegative(double value) {
    return std::isfinite(value) ? std::max(value, 0.0) : 0;
}
bool anchorOrder(const SyncAnchor &a, const SyncAnchor &b) {
    return a.sourceTime != b.sourceTime ? a.sourceTime < b.sourceTime
                                        : a.id.toUpper() < b.id.toUpper();
}
std::optional<TimelineMediaPlan> auxiliaryPlan(const TimelineMap &map,
                                               const std::optional<MediaReference> &ref,
                                               const std::optional<MediaTimeRange> &range,
                                               double duration,
                                               bool includeFreezeFrames = false,
                                               std::optional<double> clockTransition = std::nullopt) {
    if (!ref || !range)
        return std::nullopt;
    QVector<SyncAnchor> anchors = ref->syncAnchors;
    double availableDuration = range->duration;
    // Port of upstream TimelineMediaPlan.swift cameraClockTransition auto-anchor:
    // when a long/paused recording's free-running camera clock diverges near the end
    // without authored syncAnchors, derive a 2-point clamping anchor cleanly without
    // mutating the authored project JSON.
    if (clockTransition && ref->sourceEndTime && !ref->sourceTimeScale && anchors.isEmpty() &&
        std::isfinite(*clockTransition) && std::isfinite(*ref->sourceEndTime)) {
        const double transition = *clockTransition;
        const double stop = *ref->sourceEndTime;
        const double rangeEnd = range->end();
        if (transition > std::max(ref->sourceStartTime, range->start) && transition < rangeEnd &&
            stop > rangeEnd && (stop - rangeEnd) <= 10.0) {
            const double origin = ref->startOffset - ref->sourceStartTime;
            SyncAnchor a0;
            a0.sourceTime = std::max(0.0, transition + origin);
            a0.offset = 0.0;
            SyncAnchor a1;
            a1.sourceTime = std::max(a0.sourceTime, stop + origin);
            a1.offset = rangeEnd - stop;
            anchors = {a0, a1};
            availableDuration = stop - range->start;
        }
    }
    return TimelineMediaPlan(map,
                             MediaTimelinePlacement(*ref, range->start, availableDuration, duration),
                             anchors, range, includeFreezeFrames);
}
} // namespace
void MediaReference::normalize() {
    startOffset = nonnegative(startOffset);
    sourceStartTime = nonnegative(sourceStartTime);
    if (sourceTimeScale && (!std::isfinite(*sourceTimeScale) || *sourceTimeScale <= 0))
        sourceTimeScale.reset();
    if (sourceEndTime && (!std::isfinite(*sourceEndTime) || *sourceEndTime < 0))
        sourceEndTime.reset();
    for (auto &anchor : syncAnchors) {
        anchor.sourceTime = nonnegative(anchor.sourceTime);
        anchor.offset = std::isfinite(anchor.offset) ? std::clamp(anchor.offset, -10.0, 10.0) : 0;
    }
    std::sort(syncAnchors.begin(), syncAnchors.end(), anchorOrder);
}
MediaSyncAnchorCurve::MediaSyncAnchorCurve(QVector<SyncAnchor> anchors)
    : m_anchors(std::move(anchors)) {
    std::sort(m_anchors.begin(), m_anchors.end(), anchorOrder);
}
double MediaSyncAnchorCurve::offset(double time) const {
    if (!std::isfinite(time) || m_anchors.isEmpty())
        return 0;
    const double safe = std::max(time, 0.0);
    const auto &first = m_anchors.front();
    if (first.sourceTime > 1e-6 && safe <= first.sourceTime)
        return first.offset * std::clamp(safe / first.sourceTime, 0.0, 1.0);
    if (safe <= first.sourceTime)
        return first.offset;
    auto right = std::lower_bound(m_anchors.begin() + 1, m_anchors.end(), safe,
                                  [](const auto &a, double t) { return a.sourceTime < t; });
    if (right == m_anchors.end())
        return m_anchors.back().offset;
    const auto &left = *(right - 1);
    const double span = right->sourceTime - left.sourceTime;
    if (span <= 1e-6)
        return right->offset;
    return left.offset +
           (right->offset - left.offset) * std::clamp((safe - left.sourceTime) / span, 0.0, 1.0);
}
MediaTimelinePlacement::MediaTimelinePlacement(const MediaReference &ref, double availableStart,
                                               double availableDuration, double timelineDuration) {
    const double requested = nonnegative(ref.sourceStartTime),
                 available = nonnegative(availableStart),
                 end = available + nonnegative(availableDuration);
    sourceStart = std::min(std::max(requested, available), end);
    const double sourceLimit =
        std::min(std::max(ref.sourceEndTime.value_or(end), sourceStart), end);
    const double unavailableLead = std::max(sourceStart - requested, 0.0),
                 timelineLimit = nonnegative(timelineDuration);
    const double requestedScale = ref.sourceTimeScale.value_or(1);
    sourceTimeScale = std::isfinite(requestedScale) && requestedScale > 0 ? requestedScale : 1;
    timelineStart = std::min(nonnegative(ref.startOffset) + unavailableLead, timelineLimit);
    playableDuration = std::min(std::max(sourceLimit - sourceStart, 0.0) / sourceTimeScale,
                                std::max(timelineLimit - timelineStart, 0.0));
}
std::optional<double> MediaTimelinePlacement::sourceTime(double time) const {
    if (!std::isfinite(time) || time < timelineStart || time >= timelineEnd())
        return std::nullopt;
    return sourceStart + (time - timelineStart) * sourceTimeScale;
}
std::optional<double> MediaTimelinePlacement::timelineTime(double time) const {
    if (!std::isfinite(time) || time < sourceStart || time >= sourceEnd())
        return std::nullopt;
    return timelineStart + (time - sourceStart) / sourceTimeScale;
}
bool TimelineMediaPlan::sameBoundary(double a, double b) {
    return std::abs(a - b) <= 1e-9;
}
std::optional<double> TimelineMediaSlice::sourceTime(double time) const {
    if (!std::isfinite(time) ||
        (time <= outputStart && !TimelineMediaPlan::sameBoundary(time, outputStart)) ||
        time >= outputEnd())
        return std::nullopt;
    return sourceStart + std::max(time - outputStart, 0.0) * sourceTimeScale;
}
TimelineMediaPlan::TimelineMediaPlan(const TimelineMap &map) : m_duration(map.duration()) {
    for (const auto &s : map.segments())
        m_slices.push_back({s.id, s.id, s.outputStart, s.sourceStart, s.outputDuration(),
                            s.isFreezeFrame ? 0.0 : s.playbackRate, {}, s.isFreezeFrame});
}
TimelineMediaPlan::TimelineMediaPlan(const TimelineMap &map, const MediaTimelinePlacement &p,
                                     const QVector<SyncAnchor> &anchors,
                                     std::optional<MediaTimeRange> available,
                                     bool includeFreezeFrames)
    : m_duration(map.duration()) {
    const MediaSyncAnchorCurve curve(anchors);
    const double availableStart = available ? available->start : 0,
                 availableEnd = available ? available->end() : std::numeric_limits<double>::max();
    for (const auto &segment : map.segments()) {
        if (segment.isFreezeFrame) {
            if (includeFreezeFrames && segment.sourceStart >= p.timelineStart - 1e-6 &&
                segment.sourceStart <= p.timelineEnd() + 1e-6) {
                const double clamped = std::clamp(segment.sourceStart, p.timelineStart,
                                                  std::max(p.timelineEnd() - 1e-6, p.timelineStart));
                const double baseSrc = p.sourceTime(clamped).value_or(p.sourceStart);
                const double corrected =
                    std::clamp(baseSrc + curve.offset(clamped), availableStart, availableEnd);
                m_slices.push_back({segment.id, segment.id, segment.outputStart, corrected,
                                    segment.outputDuration(), 0.0, {}, true});
            }
            continue;
        }
        const double retainedStart = std::max(segment.sourceStart, p.timelineStart),
                     retainedEnd = std::min(segment.sourceEnd(), p.timelineEnd());
        if (anchors.isEmpty()) {
            const bool atStart = sameBoundary(retainedStart, segment.sourceStart),
                       atEnd = sameBoundary(retainedEnd, segment.sourceEnd());
            const double outputStart =
                atStart ? segment.outputStart
                        : segment.outputStart +
                              (retainedStart - segment.sourceStart) / segment.playbackRate;
            const double outputEnd =
                atEnd ? segment.outputEnd()
                      : segment.outputStart +
                            (retainedEnd - segment.sourceStart) / segment.playbackRate;
            const double duration =
                atStart && atEnd ? segment.outputDuration() : outputEnd - outputStart;
            if (duration > 0)
                m_slices.push_back({segment.id, segment.id, outputStart,
                                    p.sourceTime(retainedStart).value_or(p.sourceStart), duration,
                                    p.sourceTimeScale * segment.playbackRate});
            continue;
        }
        if (retainedEnd - retainedStart <= 1e-6)
            continue;
        QVector<double> boundaries{retainedStart};
        for (const auto &a : anchors)
            if (a.sourceTime > retainedStart + 1e-6 && a.sourceTime < retainedEnd - 1e-6)
                boundaries.push_back(a.sourceTime);
        boundaries.push_back(retainedEnd);
        std::sort(boundaries.begin(), boundaries.end());
        for (qsizetype i = 0; i + 1 < boundaries.size(); ++i) {
            const double begin = boundaries[i], end = boundaries[i + 1];
            const bool atStart = sameBoundary(begin, segment.sourceStart),
                       atEnd = sameBoundary(end, segment.sourceEnd());
            const double outputStart =
                atStart
                    ? segment.outputStart
                    : segment.outputStart + (begin - segment.sourceStart) / segment.playbackRate;
            const double outputEnd =
                atEnd ? segment.outputEnd()
                      : segment.outputStart + (end - segment.sourceStart) / segment.playbackRate;
            const double duration =
                atStart && atEnd ? segment.outputDuration() : outputEnd - outputStart;
            if (duration <= 1e-6)
                continue;
            const double baseStart = p.sourceStart + (begin - p.timelineStart) * p.sourceTimeScale,
                         baseEnd = p.sourceStart + (end - p.timelineStart) * p.sourceTimeScale;
            const double correctedStart =
                std::clamp(baseStart + curve.offset(begin), availableStart, availableEnd);
            const double correctedEnd =
                std::clamp(baseEnd + curve.offset(end), availableStart, availableEnd);
            if (correctedEnd - correctedStart > 1e-6)
                m_slices.push_back({segment.id, segment.id, outputStart, correctedStart, duration,
                                    (correctedEnd - correctedStart) / duration});
        }
    }
}
double TimelineMediaPlan::playableDuration() const {
    double duration = 0;
    for (const auto &s : m_slices)
        duration += s.duration;
    return duration;
}
std::optional<TimelineMediaSlice> TimelineMediaPlan::slice(double time) const {
    if (!std::isfinite(time) || time < 0)
        return std::nullopt;
    qsizetype lower = 0, upper = m_slices.size();
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        const double end = m_slices[middle].outputEnd();
        if (end < time || sameBoundary(end, time))
            lower = middle + 1;
        else
            upper = middle;
    }
    if (lower >= m_slices.size())
        return std::nullopt;
    const auto &candidate = m_slices[lower];
    return time > candidate.outputStart || sameBoundary(time, candidate.outputStart)
               ? std::optional{candidate}
               : std::nullopt;
}
std::optional<double> TimelineMediaPlan::sourceTime(double time) const {
    const auto s = slice(time);
    return s ? s->sourceTime(time) : std::nullopt;
}
ProjectTimelineMediaPlan::ProjectTimelineMediaPlan(std::optional<QVector<Segment>> sequence,
                                                   std::optional<MediaManifest> media,
                                                   MediaTimeRange primaryRange,
                                                   std::optional<MediaTimeRange> systemRange,
                                                   std::optional<MediaTimeRange> cameraRange,
                                                   std::optional<MediaTimeRange> microphoneRange,
                                                   QVector<PointerEvent> events,
                                                   const QHash<QString, double> &extraDurations,
                                                   std::optional<double> cameraClockTransition)
    : timeline(
          [&] {
              QHash<QString, double> map = extraDurations;
              map.insert(QString::fromLatin1(kPrimaryRecordingSourceId), primaryRange.duration);
              return map;
          }(),
          std::move(sequence)),
      primary(timeline),
      pointer(timeline,
              alignPointerTimeline(
                  std::move(events),
                  media && media->pointerEvents ? media->pointerEvents->startOffset : 0,
                  media && media->pointerEvents ? media->pointerEvents->sourceStartTime : 0)),
      primarySourceTimeOffset(primaryRange.start) {
    if (systemRange) {
        MediaReference ref;
        ref.relativePath = media ? media->screen.relativePath : "screen";
        ref.startOffset = std::max(systemRange->start - primaryRange.start, 0.0);
        ref.sourceStartTime = std::max(systemRange->start, primaryRange.start);
        systemAudio.emplace(timeline,
                            MediaTimelinePlacement(ref, systemRange->start, systemRange->duration,
                                                   primaryRange.duration));
    }
    camera = auxiliaryPlan(timeline, media ? media->camera : std::nullopt, cameraRange,
                           primaryRange.duration, true, cameraClockTransition);
    microphone = auxiliaryPlan(timeline, media ? media->microphone : std::nullopt, microphoneRange,
                               primaryRange.duration, false);
}
} // namespace dogsc
