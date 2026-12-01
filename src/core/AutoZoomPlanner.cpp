#include "AutoZoomPlanner.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
QVector<PointerClick> orderedClicks(QVector<PointerClick> clicks) {
    bool normalized = true;
    double previous = -1;
    for (const auto &c : std::as_const(clicks)) {
        if (!std::isfinite(c.time) || c.time < 0 || c.time < previous) {
            normalized = false;
            break;
        }
        previous = c.time;
    }
    if (normalized)
        return clicks;
    clicks.erase(std::remove_if(clicks.begin(), clicks.end(),
                                [](const auto &c) { return !std::isfinite(c.time) || c.time < 0; }),
                 clicks.end());
    std::stable_sort(clicks.begin(), clicks.end(),
                     [](const auto &a, const auto &b) { return a.time < b.time; });
    return clicks;
}
QVector<PointerClick> clickEvents(const QVector<PointerEvent> &events) {
    QVector<PointerClick> clicks;
    for (const auto &e : events)
        if (e.kind == "leftClick" || e.kind == "rightClick")
            clicks.push_back({e.time, {e.location.x(), e.location.y()}});
    return clicks;
}
QVector<QVector<PointerClick>> temporalGroups(const QVector<PointerClick> &clicks, double gap) {
    QVector<QVector<PointerClick>> groups;
    for (const auto &c : clicks) {
        if (!groups.isEmpty() && c.time - groups.back().back().time <= gap)
            groups.back().push_back(c);
        else
            groups.push_back({c});
    }
    return groups;
}
struct SpatialGroup {
    double time, minX, maxX, minY, maxY;
    explicit SpatialGroup(PointerClick c)
        : time(c.time), minX(c.location.x), maxX(c.location.x), minY(c.location.y),
          maxY(c.location.y) {}
    bool canInclude(PointerClick c, double spanX, double spanY) const {
        return std::max(maxX, c.location.x) - std::min(minX, c.location.x) <= spanX &&
               std::max(maxY, c.location.y) - std::min(minY, c.location.y) <= spanY;
    }
    void append(PointerClick c) {
        minX = std::min(minX, c.location.x);
        maxX = std::max(maxX, c.location.x);
        minY = std::min(minY, c.location.y);
        maxY = std::max(maxY, c.location.y);
    }
    CompositionPoint focus() const {
        return {(minX + maxX) / 2, (minY + maxY) / 2};
    }
};
ZoomClip clip(double start, double end, CompositionPoint focus, const AutoZoomSettings &s,
              bool last) {
    ZoomClip c;
    c.startTime = start;
    c.endTime = end;
    c.scale = s.zoomScale;
    c.focus = constrainedPoint(focus, s.safeInset);
    c.origin = ZoomOrigin::automatic;
    c.easing = s.easing;
    c.enterDuration = s.enterDuration;
    c.exitDuration = last ? s.exitDuration : 0;
    c.normalize();
    return c;
}
QVector<ZoomClip> perClickLegacy(const QVector<PointerClick> &clicks, ZoomEasingPreset easing) {
    AutoZoomSettings s;
    s.easing = easing;
    s.enterDuration = .42;
    s.exitDuration = .44;
    QVector<ZoomClip> result;
    double earliest = 0;
    for (const auto &group : temporalGroups(orderedClicks(clicks), s.clickGroupGap)) {
        QVector<double> starts{
            std::max({group.front().time - s.enterDuration * .18, earliest, 0.0})};
        for (qsizetype i = 1; i < group.size(); ++i)
            starts.push_back(std::max(group[i].time - s.enterDuration, starts.back() + .16));
        for (qsizetype i = 0; i < group.size(); ++i) {
            const bool last = i == group.size() - 1;
            const double end =
                last ? std::max(group.back().time + s.holdDuration, starts[i] + s.enterDuration)
                     : starts[i + 1];
            result.push_back(clip(starts[i], end, group[i].location, s, last));
        }
        earliest = result.back().effectEndTime();
    }
    return result;
}
QVector<ZoomClip> extendActivity(QVector<ZoomClip> planned, QVector<PointerClick> clicks,
                                 QVector<PointerEvent> events) {
    if (planned.isEmpty() || clicks.isEmpty())
        return planned;
    bool normalized = true;
    double previous = -std::numeric_limits<double>::infinity();
    for (const auto &e : std::as_const(events)) {
        if (!std::isfinite(e.time) || e.time < previous) {
            normalized = false;
            break;
        }
        previous = e.time;
    }
    if (!normalized) {
        events.erase(std::remove_if(events.begin(), events.end(),
                                    [](const auto &e) { return !std::isfinite(e.time); }),
                     events.end());
        std::stable_sort(events.begin(), events.end(),
                         [](const auto &a, const auto &b) { return a.time < b.time; });
    }
    if (!events.isEmpty() && events.front().time < 0)
        events.erase(
            std::remove_if(events.begin(), events.end(), [](const auto &e) { return e.time < 0; }),
            events.end());
    clicks = orderedClicks(std::move(clicks));
    for (qsizetype i = 0; i < planned.size(); ++i) {
        const auto c = planned[i];
        if (c.exitDuration <= .001)
            continue;
        auto clickIt = std::upper_bound(clicks.cbegin(), clicks.cend(), c.endTime + .0001,
                                        [](double t, const auto &v) { return t < v.time; });
        if (clickIt == clicks.cbegin())
            continue;
        --clickIt;
        if (clickIt->time < c.startTime - .0001)
            continue;
        const double next = i + 1 < planned.size() ? planned[i + 1].startTime
                                                   : std::numeric_limits<double>::infinity();
        double last = clickIt->time, end = last;
        auto it = std::upper_bound(events.cbegin(), events.cend(), last,
                                   [](double t, const auto &v) { return t < v.time; });
        for (; it != events.cend(); ++it) {
            if (it->time >= next - .0001 || it->time - last > 1.4)
                break;
            last = it->time;
            end = last;
        }
        if (end <= clickIt->time + .0001)
            continue;
        const double extended = std::min(std::max(c.endTime, end + .55), next);
        if (extended <= c.endTime + .0001)
            continue;
        planned[i].endTime = extended;
        if (std::isfinite(next))
            planned[i].exitDuration = std::min(c.exitDuration, std::max(next - extended, 0.0));
    }
    return planned;
}
QVector<ZoomClip> mergeConnected(QVector<ZoomClip> clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.startTime == b.startTime ? a.id < b.id : a.startTime < b.startTime;
    });
    QVector<ZoomClip> result;
    for (const auto &c : clips) {
        if (!result.isEmpty()) {
            auto &p = result.back();
            if (p.origin == ZoomOrigin::automatic && c.origin == ZoomOrigin::automatic &&
                p.exitDuration <= zoomAdjacencyTolerance &&
                std::abs(p.endTime - c.startTime) <= zoomAdjacencyTolerance &&
                std::abs(p.scale - c.scale) <= .000001 && p.easing == c.easing &&
                p.customCurve == c.customCurve) {
                p.endTime = std::max(p.endTime, c.endTime);
                p.exitDuration = c.exitDuration;
                continue;
            }
        }
        result.push_back(c);
    }
    return result;
}
bool matching(const ZoomClip &a, const ZoomClip &b, bool sourceClamped = false) {
    const auto near = [](double x, double y) { return std::abs(x - y) <= .000001; };
    return near(a.startTime, b.startTime) && near(a.scale, b.scale) && near(a.focus.x, b.focus.x) &&
           near(a.focus.y, b.focus.y) && a.easing == b.easing && a.customCurve == b.customCurve &&
           near(a.enterDuration, b.enterDuration) &&
           (sourceClamped ? (a.endTime > a.startTime && a.endTime < b.effectEndTime() - .000001 &&
                             a.exitDuration <= .000001)
                          : (near(a.endTime, b.endTime) && near(a.exitDuration, b.exitDuration)));
}
bool matchingPlan(const QVector<ZoomClip> &a, const QVector<ZoomClip> &b) {
    if (a.size() != b.size() || a.isEmpty())
        return false;
    bool all = true, prefix = true;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const bool same = matching(a[i], b[i]);
        all &= same;
        if (i + 1 < a.size())
            prefix &= same;
    }
    return all || (prefix && matching(a.back(), b.back(), true));
}
} // namespace
namespace AutoZoomPlanner {
QVector<ZoomClip> makeAnimations(QVector<PointerClick> clicks, AutoZoomSettings s) {
    QVector<ZoomClip> animations;
    double earliest = 0;
    for (const auto &group : temporalGroups(orderedClicks(std::move(clicks)), s.clickGroupGap)) {
        const double visible = 1 / std::max(s.zoomScale, 1.0);
        QVector<SpatialGroup> spatial;
        for (const auto &c : group) {
            if (!spatial.isEmpty() && spatial.back().canInclude(c, visible * .5, visible * .7))
                spatial.back().append(c);
            else
                spatial.push_back(SpatialGroup(c));
        }
        QVector<double> starts{
            std::max({group.front().time - s.enterDuration * .18, earliest, 0.0})};
        for (qsizetype i = 1; i < spatial.size(); ++i)
            starts.push_back(std::max(spatial[i].time - s.enterDuration, starts.back() + .16));
        for (qsizetype i = 0; i < spatial.size(); ++i) {
            const bool last = i + 1 == spatial.size();
            const double start = starts[i];
            const double end =
                last ? std::max(group.back().time + s.holdDuration, start + s.enterDuration)
                     : starts[i + 1];
            if (end - start > .01)
                animations.push_back(clip(start, end, spatial[i].focus(), s, last));
        }
        earliest = animations.isEmpty() ? group.back().time : animations.back().effectEndTime();
    }
    return animations;
}
QVector<ZoomClip> makeAnimations(const QVector<PointerEvent> &events, double scale,
                                 ZoomEasingPreset easing, double duration) {
    auto clicks = clickEvents(events);
    AutoZoomSettings s;
    s.zoomScale = scale;
    s.easing = easing;
    s.enterDuration = s.exitDuration = std::clamp(duration, 0.0, 5.0);
    auto planned = makeAnimations(clicks, s);
    return mergeConnected(extendActivity(std::move(planned), std::move(clicks), events));
}
QVector<ZoomClip> repairingLegacyAutomaticAnimations(const QVector<ZoomClip> &animations,
                                                     const QVector<PointerEvent> &events,
                                                     ZoomEasingPreset easing, double duration) {
    if (animations.isEmpty() ||
        std::any_of(animations.cbegin(), animations.cend(),
                    [](const auto &c) { return c.origin != ZoomOrigin::automatic; }))
        return animations;
    const auto clicks = clickEvents(events);
    QVector<ZoomEasingPreset> easings{easing};
    if (easing != ZoomEasingPreset::cubic)
        easings.push_back(ZoomEasingPreset::cubic);
    duration = std::clamp(duration, 0.0, 5.0);
    for (const auto candidate : easings) {
        AutoZoomSettings s;
        s.easing = candidate;
        s.enterDuration = s.exitDuration = duration;
        const auto segmented = makeAnimations(clicks, s),
                   extended = extendActivity(segmented, clicks, events);
        if (matchingPlan(animations, segmented) || matchingPlan(animations, extended)) {
            auto upgraded = mergeConnected(animations);
            for (auto &c : upgraded)
                c.easing = easing;
            return upgraded;
        }
    }
    for (const auto candidate : easings) {
        AutoZoomSettings s;
        s.easing = candidate;
        s.enterDuration = .42;
        s.exitDuration = .44;
        const auto legacy = makeAnimations(clicks, s), perClick = perClickLegacy(clicks, candidate);
        if (matchingPlan(animations, legacy) ||
            matchingPlan(animations, extendActivity(legacy, clicks, events)) ||
            matchingPlan(animations, perClick) ||
            matchingPlan(animations, extendActivity(perClick, clicks, events)))
            return makeAnimations(events, 1.6, easing, duration);
    }
    return animations;
}
QVector<ZoomClip> clipped(const QVector<ZoomClip> &animations, double duration) {
    if (!std::isfinite(duration) || duration <= 0)
        return {};
    QVector<ZoomClip> result;
    for (auto c : animations) {
        if (c.startTime >= duration)
            continue;
        c.endTime = std::min(c.endTime, duration);
        c.exitDuration = std::min(c.exitDuration, std::max(duration - c.endTime, 0.0));
        if (c.endTime - c.startTime > .01)
            result.push_back(c);
    }
    return result;
}
} // namespace AutoZoomPlanner
RecordingPointerFinalizationResult
finalizeRecordingPointer(QVector<PointerEvent> events, double offset, double start, bool automatic,
                         ZoomEasingPreset easing, double duration,
                         const std::function<bool()> &cancelled) {
    const auto check = [&] {
        if (cancelled())
            throw std::runtime_error("光标收尾已取消。");
    };
    check();
    auto aligned = alignPointerTimeline(std::move(events), offset, start);
    check();
    auto animations = AutoZoomPlanner::makeAnimations(automatic ? aligned : QVector<PointerEvent>{},
                                                      1.6, easing, duration);
    check();
    return {std::move(aligned), std::move(animations)};
}
} // namespace dogsc
