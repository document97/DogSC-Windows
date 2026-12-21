#include "Timeline.h"
#include "MediaTimeline.h"
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

namespace dogsc {
namespace {
constexpr double epsilon = 1.0 / 120000;
void require(bool ok, const char *error) {
    if (!ok)
        throw std::invalid_argument(error);
}
} // namespace
TimelineMap::TimelineMap(double duration, std::optional<QVector<Segment>> sequence)
    : TimelineMap(QHash<QString, double>{{QString::fromLatin1(kPrimaryRecordingSourceId), duration}},
                  std::move(sequence)) {}

TimelineMap::TimelineMap(const QHash<QString, double> &sourceDurations,
                         std::optional<QVector<Segment>> sequence) {
    const QString primaryId = QString::fromLatin1(kPrimaryRecordingSourceId);
    const double primaryDuration = sourceDurations.value(primaryId, 0.0);
    require(std::isfinite(primaryDuration) && primaryDuration > 0, "invalidFullSourceDuration");
    QVector<Segment> authored = sequence.value_or(
        QVector<Segment>{{"00000000-0000-4000-8000-000000000001", 0, primaryDuration, 1}});
    require(!authored.isEmpty(), "emptyEditedSequence");
    QSet<QString> ids;
    double outputStart = 0;
    for (const auto &segment : authored) {
        require(!segment.id.isEmpty() && !ids.contains(segment.id), "duplicateOrEmptySegmentID");
        ids.insert(segment.id);
        require(std::isfinite(segment.sourceStart) && segment.sourceStart >= 0 &&
                    std::isfinite(segment.sourceDuration) && segment.sourceDuration > 0 &&
                    std::isfinite(segment.playbackRate) && segment.playbackRate > 0 &&
                    std::isfinite(segment.sourceStart + segment.sourceDuration),
                "invalidSegment");
        double segSourceDuration = primaryDuration;
        if (segment.isExternalMedia()) {
            segSourceDuration = segment.mediaFileDuration > 0.0
                                    ? segment.mediaFileDuration
                                    : (segment.sourceStart + segment.sourceDuration);
        } else if (sourceDurations.contains(segment.resolvedSourceId())) {
            segSourceDuration = sourceDurations.value(segment.resolvedSourceId());
        } else if (!segment.sourceId.isEmpty() && segment.sourceId != primaryId) {
            // Unknown additional source fallback: allow its own span if not passed in single-duration map.
            segSourceDuration = segment.sourceStart + segment.sourceDuration;
        }
        require(std::isfinite(segSourceDuration) && segSourceDuration > 0,
                "invalidFullSourceDuration");
        if (segment.isFreezeFrame) {
            require(segment.sourceStart <= segSourceDuration + epsilon, "segmentOutsideSource");
        } else {
            require(segment.sourceStart < segSourceDuration &&
                        segment.sourceStart + segment.sourceDuration <= segSourceDuration + epsilon,
                    "segmentOutsideSource");
        }
        ResolvedSegment resolved;
        static_cast<Segment &>(resolved) = segment;
        if (!segment.isFreezeFrame) {
            resolved.sourceDuration =
                std::min(segment.sourceDuration, segSourceDuration - segment.sourceStart);
        }
        resolved.outputStart = outputStart;
        outputStart += resolved.outputDuration();
        require(std::isfinite(outputStart), "outputDurationOverflow");
        m_segments.push_back(resolved);
    }
    // Check non-overlapping source spans per recording source (external media and freeze frames can reuse source frames).
    QHash<QString, QVector<ResolvedSegment>> bySourceMap;
    for (const auto &s : m_segments) {
        if (!s.isExternalMedia() && !s.isFreezeFrame)
            bySourceMap[s.resolvedSourceId()].push_back(s);
    }
    for (auto it = bySourceMap.begin(); it != bySourceMap.end(); ++it) {
        auto &bySource = it.value();
        std::sort(bySource.begin(), bySource.end(),
                  [](const auto &a, const auto &b) { return a.sourceStart < b.sourceStart; });
        for (qsizetype i = 1; i < bySource.size(); ++i)
            require(bySource[i].sourceStart >= bySource[i - 1].sourceEnd() - epsilon,
                    "overlappingSourceSegments");
    }
}
double TimelineMap::duration() const {
    return m_segments.back().outputEnd();
}
std::optional<ResolvedSegment> TimelineMap::segmentAt(double time) const {
    if (!std::isfinite(time) || time < 0 || time >= duration())
        return std::nullopt;
    auto it = std::upper_bound(m_segments.begin(), m_segments.end(), time,
                               [](double t, const auto &s) { return t < s.outputEnd(); });
    if (it == m_segments.end() || time < it->outputStart)
        return std::nullopt;
    return *it;
}
std::optional<double> TimelineMap::sourceTime(double t) const {
    const auto s = segmentAt(t);
    if (!s)
        return std::nullopt;
    if (s->isFreezeFrame)
        return s->sourceStart;
    return s->sourceStart + (t - s->outputStart) * s->playbackRate;
}
std::optional<double> TimelineMap::outputTime(double t) const {
    if (!std::isfinite(t))
        return std::nullopt;
    for (const auto &s : m_segments)
        if (t >= s.sourceStart && t < s.sourceEnd())
            return s.outputStart + (t - s.sourceStart) / s.playbackRate;
    return std::nullopt;
}
QVector<PointerGroup> TimelineMap::mapPointerEvents(QVector<PointerEvent> events) const {
    // Stable ordering retains equal-time event semantics and per-cut ownership.
    events.erase(std::remove_if(events.begin(), events.end(),
                                [](const auto &e) { return !std::isfinite(e.time); }),
                 events.end());
    std::stable_sort(events.begin(), events.end(),
                     [](const auto &a, const auto &b) { return a.time < b.time; });
    QVector<PointerGroup> groups;
    for (const auto &s : m_segments) {
        PointerGroup group{s.id, s.outputStart, s.outputDuration(), {}};
        if (s.isFreezeFrame) {
            auto upper = std::upper_bound(events.begin(), events.end(), s.sourceStart,
                                          [](double t, const auto &e) { return t < e.time; });
            if (upper != events.begin()) {
                auto seed = *(upper - 1);
                seed.time = s.outputStart;
                seed.kind = "move";
                group.events.push_back(seed);
            } else if (!events.isEmpty()) {
                auto seed = events.front();
                seed.time = s.outputStart;
                seed.kind = "move";
                group.events.push_back(seed);
            }
            groups.push_back(group);
            continue;
        }
        auto lower = std::lower_bound(events.begin(), events.end(), s.sourceStart,
                                      [](const auto &e, double t) { return e.time < t; });
        auto upper = std::lower_bound(events.begin(), events.end(), s.sourceEnd(),
                                      [](const auto &e, double t) { return e.time < t; });
        if ((lower == upper || std::abs(lower->time - s.sourceStart) >= 0.000001) &&
            lower != events.begin()) {
            auto seed = *(lower - 1);
            seed.time = s.outputStart;
            seed.kind = "move";
            group.events.push_back(seed);
        }
        for (auto it = lower; it != upper; ++it) {
            auto event = *it;
            event.time = s.outputStart + (event.time - s.sourceStart) / s.playbackRate;
            group.events.push_back(event);
        }
        groups.push_back(group);
    }
    return groups;
}
OutputFrameSchedule::OutputFrameSchedule(double duration, int fps) {
    require(std::isfinite(duration) && duration >= 0, "invalidDuration");
    require(fps == 24 || fps == 30 || fps == 45 || fps == 60 || fps == 90 || fps == 120 ||
                fps == 165,
            "unsupportedFrameRate");
    // 90000 divides cleanly by 24/30/45/60/90/120; 990000 (= lcm(90000, 165)) also divides by 165.
    m_timescale = (90000 % fps == 0) ? 90000 : 990000;
    m_ticks = m_timescale / fps;
    double scaled = duration * fps;
    require(std::isfinite(scaled), "durationTooLong");
    const double nearest = std::round(scaled);
    auto ulp = [](double v) {
        return std::nextafter(v, std::numeric_limits<double>::infinity()) - v;
    };
    const double tolerance = std::max(ulp(scaled), ulp(nearest)) * 4;
    if (std::abs(scaled - nearest) <= tolerance)
        scaled = nearest;
    // Compare in extended precision before the signed integer conversion.
    const long double count = std::ceil(static_cast<long double>(scaled));
    const qint64 max = std::numeric_limits<qint64>::max() / m_ticks + 1;
    require(count < static_cast<long double>(max), "durationTooLong");
    m_count = static_cast<qint64>(count);
}
std::optional<FrameTimestamp> OutputFrameSchedule::frame(qint64 i) const {
    if (i < 0 || i >= m_count)
        return std::nullopt;
    return FrameTimestamp{i, i * m_ticks, m_timescale};
}
std::optional<double> inferAuxiliaryRate(double begin, double end, double placement,
                                         double duration) {
    double sourceSpan = end - begin, primarySpan = duration - std::max(placement, 0.0);
    if (!std::isfinite(sourceSpan) || !std::isfinite(primarySpan) || sourceSpan <= 0.1 ||
        primarySpan <= 0.1)
        return std::nullopt;
    double rate = sourceSpan / primarySpan;
    return rate >= 0.9 && rate <= 1.1 ? std::optional{rate} : std::nullopt;
}
} // namespace dogsc
