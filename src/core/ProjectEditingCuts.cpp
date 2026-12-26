// ProjectTimelineEditing.swift and ProjectTimelineEditingTransforms.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "ProjectEditing.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
constexpr double epsilon = 1.0 / 120000;
void require(bool valid, const char *reason) {
    if (!valid)
        throw std::invalid_argument(reason);
}
struct Deletion {
    double start, end;
    double duration() const {
        return end - start;
    }
    double map(double time) const {
        if (time <= start)
            return time;
        if (time >= end)
            return time - duration();
        return start;
    }
};
QVector<Segment> authored(const TimelineMap &map) {
    QVector<Segment> result;
    for (const auto &segment : map.segments())
        result.push_back(segment);
    return result;
}
qsizetype indexOf(const TimelineMap &map, const QString &id) {
    const auto &segments = map.segments();
    for (qsizetype i = 0; i < segments.size(); ++i)
        if (segments[i].id == id)
            return i;
    throw std::invalid_argument("找不到要编辑的主片段。");
}
template <class Clip> void sortTimed(QVector<Clip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.timing.startTime == b.timing.startTime ? a.id.toUpper() < b.id.toUpper()
                                                        : a.timing.startTime < b.timing.startTime;
    });
}
void sortZoom(QVector<ZoomClip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.startTime == b.startTime ? a.id.toUpper() < b.id.toUpper()
                                          : a.startTime < b.startTime;
    });
}
void sortMotion(ProjectTimeline &result) {
    sortZoom(result.zoomClips);
    sortTimed(result.screenMotionClips);
    sortTimed(result.cameraMotionClips);
}
ProjectTimeline insertOutput(ProjectTimeline result, double time, double amount) {
    for (auto &clip : result.zoomClips) {
        if (clip.startTime >= time - epsilon) {
            clip.startTime += amount;
            clip.endTime += amount;
        } else if (clip.endTime > time + epsilon)
            clip.endTime += amount;
    }
    const auto insert = [=](auto &clips) {
        for (auto &clip : clips) {
            auto &timing = clip.timing;
            if (timing.startTime >= time - epsilon)
                timing.startTime += amount;
            else if (timing.endTime() > time + epsilon)
                timing.duration += amount;
        }
    };
    insert(result.screenMotionClips);
    insert(result.cameraMotionClips);
    insert(result.mosaicClips);
    insert(result.stickerClips);
    insert(result.audioClips);
    insert(result.videoClips);
    insert(result.subtitleCues);
    insert(result.animationClips);
    sortMotion(result);
    return result;
}
double continuedPhase(double offset, double start, double duration, Deletion deletion) {
    const double safe = std::clamp(offset, 0.0, 1.0);
    if (duration <= epsilon || start < deletion.start - epsilon || start >= deletion.end - epsilon)
        return safe;
    const double elapsed = std::clamp((deletion.start - start) / duration, 0.0, 1.0);
    return safe + (1 - safe) * elapsed;
}
std::optional<OverlayTiming> ripple(OverlayTiming timing, Deletion deletion, bool tail) {
    if (timing.endTime() <= deletion.start + epsilon)
        return timing;
    if (tail) {
        if (timing.startTime >= deletion.start - epsilon)
            return std::nullopt;
        return OverlayTiming{timing.startTime, std::max(deletion.start - timing.startTime, 0.0)};
    }
    if (timing.startTime >= deletion.end - epsilon) {
        timing.startTime -= deletion.duration();
        return timing;
    }
    if (timing.startTime >= deletion.start - epsilon && timing.endTime() <= deletion.end + epsilon)
        return std::nullopt;
    const double start = deletion.map(timing.startTime), end = deletion.map(timing.endTime());
    if (end - start <= epsilon)
        return std::nullopt;
    return OverlayTiming{start, end - start};
}
std::optional<TransitionTiming> ripple(TransitionTiming timing, Deletion deletion, bool tail) {
    timing.preserveTransitionIntent();
    if (timing.effectEndTime() <= deletion.start + epsilon)
        return timing;
    // Unlike zoom, the source removes a fully deleted transition before the tail check.
    if (timing.startTime >= deletion.start - epsilon && timing.endTime() <= deletion.end + epsilon)
        return std::nullopt;
    if (tail)
        return timing.startTime >= deletion.start - epsilon ? std::nullopt : std::optional(timing);
    if (timing.startTime >= deletion.end - epsilon) {
        timing.startTime -= deletion.duration();
        return timing;
    }
    const double start = deletion.map(timing.startTime), end = deletion.map(timing.endTime());
    if (end - start <= epsilon)
        return std::nullopt;
    auto edited = timing;
    edited.startTime = start;
    edited.duration = end - start;
    edited.leadInDuration =
        std::clamp(deletion.map(timing.leadInEndTime()) - start, 0.0, edited.duration);
    edited.leadInProgressOffset =
        continuedPhase(timing.leadInProgressOffset, timing.startTime,
                       std::min(timing.leadInDuration, timing.duration), deletion);
    edited.returnDuration = std::max(deletion.map(timing.effectEndTime()) - end, 0.0);
    edited.returnProgressOffset = continuedPhase(timing.returnProgressOffset, timing.endTime(),
                                                 timing.returnDuration, deletion);
    return edited;
}
std::optional<ZoomClip> ripple(ZoomClip clip, Deletion deletion, bool tail) {
    clip.preserveTransitionIntent();
    if (clip.effectEndTime() <= deletion.start + epsilon)
        return clip;
    if (tail)
        return clip.startTime >= deletion.start - epsilon ? std::nullopt : std::optional(clip);
    if (clip.startTime >= deletion.end - epsilon) {
        clip.startTime -= deletion.duration();
        clip.endTime -= deletion.duration();
        return clip;
    }
    if (clip.startTime >= deletion.start - epsilon && clip.endTime <= deletion.end + epsilon)
        return std::nullopt;
    const double start = deletion.map(clip.startTime), end = deletion.map(clip.endTime);
    if (end - start <= epsilon)
        return std::nullopt;
    auto edited = clip;
    edited.startTime = start;
    edited.endTime = end;
    edited.enterDuration = std::clamp(
        deletion.map(std::min(clip.startTime + clip.enterDuration, clip.endTime)) - start, 0.0,
        end - start);
    edited.enterProgressOffset =
        continuedPhase(clip.enterProgressOffset, clip.startTime,
                       std::min(clip.enterDuration, clip.duration()), deletion);
    edited.exitDuration = std::max(deletion.map(clip.effectEndTime()) - end, 0.0);
    edited.exitProgressOffset =
        continuedPhase(clip.exitProgressOffset, clip.endTime, clip.exitDuration, deletion);
    return edited;
}
template <class Clip>
QVector<Clip> rippleTimed(const QVector<Clip> &clips, Deletion deletion, bool tail) {
    QVector<Clip> result;
    for (auto clip : clips)
        if (const auto timing = ripple(clip.timing, deletion, tail)) {
            clip.timing = *timing;
            result.push_back(clip);
        }
    return result;
}
bool restoreEntry(double start, double duration, Deletion deletion) {
    return duration > epsilon && start < deletion.end - epsilon &&
           start + duration > deletion.start + epsilon;
}
template <class Clip>
void restoreTransitions(const QVector<Clip> &original, QVector<Clip> &mapped, Deletion deletion,
                        double defaultTransition) {
    auto ordered = original;
    sortTimed(ordered);
    for (qsizetype index = 0; index < mapped.size(); ++index) {
        const auto oldIt = std::find_if(ordered.cbegin(), ordered.cend(), [&](const auto &clip) {
            return clip.id == mapped[index].id;
        });
        if (oldIt == ordered.cend())
            continue;
        const auto &old = oldIt->timing;
        auto &current = mapped[index].timing;
        if (restoreEntry(old.startTime, std::min(old.leadInDuration, old.duration), deletion)) {
            current.leadInDuration = std::min(old.requestedLeadInDuration(), current.duration);
            current.leadInProgressOffset =
                old.startTime >= deletion.start - epsilon ? 0 : old.leadInProgressOffset;
        }
        const qsizetype oldIndex = oldIt - ordered.cbegin();
        const bool touchedSuccessor =
            oldIndex + 1 < ordered.size() && std::abs(ordered[oldIndex + 1].timing.startTime -
                                                      old.endTime()) <= zoomAdjacencyTolerance;
        if (old.returnDuration <= epsilon && !old.preferredReturnDuration && !touchedSuccessor) {
            current.preferredReturnDuration = 0;
            continue;
        }
        const double requested = old.requestedReturnDuration(defaultTransition);
        current.preferredReturnDuration = requested;
        const std::optional<double> gap =
            index + 1 < mapped.size()
                ? std::optional(
                      std::max(mapped[index + 1].timing.startTime - current.endTime(), 0.0))
                : std::nullopt;
        if (gap && *gap <= zoomAdjacencyTolerance)
            continue;
        current.returnDuration = std::min(requested, gap.value_or(requested));
        current.returnProgressOffset =
            old.endTime() >= deletion.start - epsilon && old.endTime() < deletion.end - epsilon
                ? 0
                : old.returnProgressOffset;
        if (old.returnDuration <= epsilon)
            current.returnProgressOffset = 0;
    }
}
ProjectTimeline rippleTimeline(const ProjectTimeline &timeline, QVector<Segment> segments,
                               Deletion deletion, bool tail, double duration,
                               double defaultTransition) {
    auto result = timeline;
    result.sourceSequence.segments = segments;
    auto pruneBySegments = [&](auto &map) {
        for (auto it = map.begin(); it != map.end();) {
            const bool exists =
                std::any_of(segments.cbegin(), segments.cend(),
                            [&](const auto &segment) { return segment.id == it.key(); });
            if (!exists)
                it = map.erase(it);
            else
                ++it;
        }
    };
    pruneBySegments(result.primarySegmentAudioOverrides);
    pruneBySegments(result.segmentSceneStyles);
    pruneBySegments(result.segmentTransitions);
    const auto &locks = timeline.trackLocks;
    if (!locks.zoom) {
        result.zoomClips.clear();
        for (auto clip : timeline.zoomClips)
            if (auto mapped = ripple(clip, deletion, tail))
                result.zoomClips.push_back(*mapped);
    }
    if (!locks.screenMotion)
        result.screenMotionClips = rippleTimed(timeline.screenMotionClips, deletion, tail);
    if (!locks.cameraMotion)
        result.cameraMotionClips = rippleTimed(timeline.cameraMotionClips, deletion, tail);
    if (!locks.overlays) {
        result.mosaicClips = rippleTimed(timeline.mosaicClips, deletion, tail);
        result.stickerClips = rippleTimed(timeline.stickerClips, deletion, tail);
        result.videoClips = rippleTimed(timeline.videoClips, deletion, tail);
        result.animationClips = rippleTimed(timeline.animationClips, deletion, tail);
    }
    if (!locks.audio)
        result.audioClips = rippleTimed(timeline.audioClips, deletion, tail);
    if (!locks.subtitles)
        result.subtitleCues = rippleTimed(timeline.subtitleCues, deletion, tail);
    sortMotion(result);
    if (!tail) {
        if (!locks.zoom) {
            for (qsizetype index = 0; index < result.zoomClips.size(); ++index) {
                auto &current = result.zoomClips[index];
                const auto it = std::find_if(timeline.zoomClips.cbegin(), timeline.zoomClips.cend(),
                                             [&](const auto &clip) { return clip.id == current.id; });
                if (it == timeline.zoomClips.cend())
                    continue;
                const auto &old = *it;
                if (restoreEntry(old.startTime, std::min(old.enterDuration, old.duration()),
                                 deletion)) {
                    current.enterDuration = std::min(old.requestedEnterDuration(), current.duration());
                    current.enterProgressOffset =
                        old.startTime >= deletion.start - epsilon ? 0 : old.enterProgressOffset;
                }
                const double requested = old.requestedExitDuration(defaultTransition);
                current.preferredExitDuration = requested;
                const std::optional<double> gap =
                    index + 1 < result.zoomClips.size()
                        ? std::optional(
                              std::max(result.zoomClips[index + 1].startTime - current.endTime, 0.0))
                        : std::nullopt;
                if (gap && *gap <= zoomAdjacencyTolerance)
                    continue;
                current.exitDuration = std::min(requested, gap.value_or(requested));
                current.exitProgressOffset =
                    old.endTime >= deletion.start - epsilon && old.endTime < deletion.end - epsilon
                        ? 0
                        : old.exitProgressOffset;
                if (old.exitDuration <= epsilon)
                    current.exitProgressOffset = 0;
            }
        }
        if (!locks.screenMotion)
            restoreTransitions(timeline.screenMotionClips, result.screenMotionClips, deletion,
                               defaultTransition);
        if (!locks.cameraMotion)
            restoreTransitions(timeline.cameraMotionClips, result.cameraMotionClips, deletion,
                               defaultTransition);
    }
    validateTimeline(result, duration);
    return result;
}
void copyAudio(ProjectTimeline &result, const QString &from, const QString &to) {
    if (result.primarySegmentAudioOverrides.contains(from))
        result.primarySegmentAudioOverrides[to] = result.primarySegmentAudioOverrides[from];
    else
        result.primarySegmentAudioOverrides.remove(to);
}
void requireNewId(const TimelineMap &map, const QString &id) {
    require(std::none_of(map.segments().cbegin(), map.segments().cend(),
                         [&](const auto &segment) { return segment.id == id; }),
            "主片段数据重复，无法继续编辑。");
}
qsizetype junctionIndex(const TimelineMap &map, const QString &previous, const QString &next) {
    const auto index = indexOf(map, previous);
    require(index + 1 < map.segments().size() && map.segments()[index + 1].id == next,
            "找不到要恢复的主片段连接点。");
    return index;
}
double reorderedOffset(double time, const TimelineMap &oldMap,
                       const QMap<QString, double> &starts) {
    const double probe = std::clamp(time, 0.0, std::max(oldMap.duration() - epsilon, 0.0));
    const auto owner = oldMap.segmentAt(probe);
    if (!owner || !starts.contains(owner->id))
        return 0;
    return starts[owner->id] - owner->outputStart;
}
template <class Clip>
QVector<Clip> remapTimed(const QVector<Clip> &clips, const TimelineMap &oldMap,
                         const QMap<QString, double> &starts, double duration) {
    QVector<Clip> translated;
    for (auto clip : clips) {
        const double delta = reorderedOffset(clip.timing.startTime, oldMap, starts);
        clip.timing.startTime = std::clamp(clip.timing.startTime + delta, 0.0, duration);
        clip.timing.duration =
            std::min(clip.timing.duration, std::max(duration - clip.timing.startTime, 0.0));
        if constexpr (std::is_same_v<Clip, ScreenMotionClip> ||
                      std::is_same_v<Clip, CameraMotionClip>) {
            clip.timing.leadInDuration = std::min(clip.timing.leadInDuration, clip.timing.duration);
            clip.timing.returnDuration = std::min(clip.timing.returnDuration,
                                                  std::max(duration - clip.timing.endTime(), 0.0));
        }
        if (clip.timing.duration > epsilon)
            translated.push_back(clip);
    }
    if constexpr (std::is_same_v<Clip, StickerClip>) {
        std::stable_sort(translated.begin(), translated.end(), [](const auto &a, const auto &b) {
            return a.layerIndex == b.layerIndex ? a.id.toUpper() < b.id.toUpper()
                                                : a.layerIndex < b.layerIndex;
        });
    } else
        sortTimed(translated);
    if constexpr (std::is_same_v<Clip, ScreenMotionClip> ||
                  std::is_same_v<Clip, CameraMotionClip>) {
        QVector<Clip> normalized;
        for (const auto &clip : translated) {
            if (!normalized.isEmpty()) {
                auto previous = normalized.takeLast();
                if (previous.timing.endTime() > clip.timing.startTime) {
                    previous.timing.duration =
                        std::max(clip.timing.startTime - previous.timing.startTime, 0.0);
                    previous.timing.leadInDuration =
                        std::min(previous.timing.leadInDuration, previous.timing.duration);
                }
                if (previous.timing.duration > epsilon) {
                    const double gap =
                        std::max(clip.timing.startTime - previous.timing.endTime(), 0.0);
                    if (gap > zoomAdjacencyTolerance)
                        previous.timing.returnDuration =
                            std::min(previous.timing.returnDuration, gap);
                    normalized.push_back(previous);
                }
            }
            normalized.push_back(clip);
        }
        return normalized;
    }
    return translated;
}
QVector<ZoomClip> remapZoom(const QVector<ZoomClip> &clips, const TimelineMap &oldMap,
                            const QMap<QString, double> &starts, double duration) {
    QVector<ZoomClip> translated, normalized;
    for (auto clip : clips) {
        const double delta = reorderedOffset(clip.startTime, oldMap, starts);
        clip.preserveTransitionIntent();
        clip.startTime = std::clamp(clip.startTime + delta, 0.0, duration);
        clip.endTime = std::clamp(clip.endTime + delta, clip.startTime, duration);
        clip.enterDuration = std::min(clip.enterDuration, clip.duration());
        clip.exitDuration = std::min(clip.exitDuration, std::max(duration - clip.endTime, 0.0));
        if (clip.duration() > epsilon)
            translated.push_back(clip);
    }
    sortZoom(translated);
    for (const auto &clip : translated) {
        if (!normalized.isEmpty()) {
            auto previous = normalized.takeLast();
            if (previous.endTime > clip.startTime) {
                previous.endTime = std::max(clip.startTime, previous.startTime);
                previous.enterDuration = std::min(previous.enterDuration, previous.duration());
            }
            if (previous.duration() > epsilon) {
                const double gap = std::max(clip.startTime - previous.endTime, 0.0);
                if (gap > zoomAdjacencyTolerance)
                    previous.exitDuration = std::min(previous.exitDuration, gap);
                normalized.push_back(previous);
            }
        }
        normalized.push_back(clip);
    }
    return normalized;
}
} // namespace
ProjectTimeline trimPrimarySegment(const ProjectTimeline &timeline, const QString &id,
                                   RecordingSegmentTrimEdge edge, double time, double duration,
                                   double defaultTransition) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto index = indexOf(map, id);
    const auto resolved = map.segments()[index];
    require(std::isfinite(time), "裁剪点必须位于允许的主片段范围内。");
    auto segments = authored(map);
    const bool left = edge == RecordingSegmentTrimEdge::left;
    const double boundary = left ? resolved.outputStart : resolved.outputEnd();
    if (std::abs(time - boundary) <= epsilon)
        return timeline;
    if ((left && time < boundary - epsilon) || (!left && time > boundary + epsilon)) {
        const double amount = std::abs(time - boundary),
                     sourceAmount = amount * resolved.playbackRate;
        if (resolved.isFreezeFrame) {
            segments[index].sourceDuration += sourceAmount;
        } else {
            double neighbor = left ? 0 : duration;
            for (qsizetype i = 0; i < segments.size(); ++i)
                if (i != index && !segments[i].isFreezeFrame) {
                    const auto &s = segments[i];
                    if (left && s.sourceStart + s.sourceDuration <= resolved.sourceStart + epsilon)
                        neighbor = std::max(neighbor, s.sourceStart + s.sourceDuration);
                    if (!left && s.sourceStart >= resolved.sourceEnd() - epsilon)
                        neighbor = std::min(neighbor, s.sourceStart);
                }
            const double available = std::max(
                left ? resolved.sourceStart - neighbor : neighbor - resolved.sourceEnd(), 0.0);
            require(sourceAmount <= available + epsilon, "恢复裁剪不能覆盖其他保留的素材。");
            if (left)
                segments[index].sourceStart -= sourceAmount;
            segments[index].sourceDuration += sourceAmount;
        }
        auto result = insertOutput(timeline, boundary, amount);
        result.sourceSequence.segments = segments;
        validateTimeline(result, duration);
        return result;
    }
    require(time > resolved.outputStart + epsilon && time < resolved.outputEnd() - epsilon,
            "裁剪点必须位于主片段内部。");
    Deletion deletion;
    if (left) {
        const double sourceAmount = (time - resolved.outputStart) * resolved.playbackRate;
        if (!resolved.isFreezeFrame)
            segments[index].sourceStart += sourceAmount;
        segments[index].sourceDuration -= sourceAmount;
        deletion = {resolved.outputStart, time};
    } else {
        segments[index].sourceDuration = (time - resolved.outputStart) * resolved.playbackRate;
        deletion = {time, resolved.outputEnd()};
    }
    return rippleTimeline(timeline, segments, deletion, deletion.end >= map.duration() - epsilon,
                          duration, defaultTransition);
}
ProjectTimeline removePrimarySegment(const ProjectTimeline &timeline, const QString &id,
                                     double duration, double defaultTransition) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto index = indexOf(map, id);
    require(map.segments().size() > 1, "不能删除最后一个主片段。");
    const auto removed = map.segments()[index];
    auto segments = authored(map);
    segments.removeAt(index);
    return rippleTimeline(timeline, segments, {removed.outputStart, removed.outputEnd()},
                          removed.outputEnd() >= map.duration() - epsilon, duration,
                          defaultTransition);
}
ProjectTimeline movePrimarySegment(const ProjectTimeline &timeline, const QString &id,
                                   qsizetype requestedIndex, double duration) {
    validateTimeline(timeline, duration);
    TimelineMap oldMap(duration, timeline.sourceSequence.segments);
    const auto oldIndex = indexOf(oldMap, id);
    const auto finalIndex = std::clamp(requestedIndex, qsizetype(0), oldMap.segments().size() - 1);
    if (finalIndex == oldIndex)
        return timeline;
    auto segments = authored(oldMap);
    const auto moved = segments.takeAt(oldIndex);
    segments.insert(finalIndex, moved);
    TimelineMap newMap(duration, segments);
    QMap<QString, double> starts;
    for (const auto &segment : newMap.segments())
        starts[segment.id] = segment.outputStart;
    auto result = timeline;
    result.sourceSequence.segments = segments;
    const auto &locks = timeline.trackLocks;
    if (!locks.zoom)
        result.zoomClips = remapZoom(timeline.zoomClips, oldMap, starts, newMap.duration());
    if (!locks.screenMotion)
        result.screenMotionClips =
            remapTimed(timeline.screenMotionClips, oldMap, starts, newMap.duration());
    if (!locks.cameraMotion)
        result.cameraMotionClips =
            remapTimed(timeline.cameraMotionClips, oldMap, starts, newMap.duration());
    if (!locks.overlays) {
        result.mosaicClips = remapTimed(timeline.mosaicClips, oldMap, starts, newMap.duration());
        result.stickerClips = remapTimed(timeline.stickerClips, oldMap, starts, newMap.duration());
        result.animationClips = remapTimed(timeline.animationClips, oldMap, starts, newMap.duration());
    }
    if (!locks.subtitles)
        result.subtitleCues = remapTimed(timeline.subtitleCues, oldMap, starts, newMap.duration());
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline restorePrimaryGap(const ProjectTimeline &timeline, const QString &previous,
                                  const QString &next, const QString &restoredId, double duration) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    requireNewId(map, restoredId);
    const auto index = junctionIndex(map, previous, next);
    const auto &before = map.segments()[index];
    const auto &after = map.segments()[index + 1];
    require(!before.isFreezeFrame && !after.isFreezeFrame && !before.isExternalMedia() &&
                !after.isExternalMedia() && before.resolvedSourceId() == after.resolvedSourceId(),
            "只能恢复同一录屏源之间的已删除区间。");
    const double restoredDuration = after.sourceStart - before.sourceEnd();
    require(restoredDuration > epsilon, "连接点没有可恢复的源素材。");
    auto result = insertOutput(timeline, before.outputEnd(), restoredDuration);
    auto segments = authored(map);
    Segment restored{restoredId, before.sourceEnd(), restoredDuration, 1};
    restored.sourceId = before.sourceId;
    segments.insert(index + 1, restored);
    result.sourceSequence.segments = segments;
    copyAudio(result, previous, restoredId);
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline restorePrimaryLeadingGap(const ProjectTimeline &timeline, const QString &id,
                                         double duration) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto first = map.segments().first();
    require(first.sourceStart > epsilon, "开头没有可恢复的源素材。");
    requireNewId(map, id);
    auto result = insertOutput(timeline, 0, first.sourceStart);
    auto segments = authored(map);
    segments.prepend({id, 0, first.sourceStart, 1});
    result.sourceSequence.segments = segments;
    copyAudio(result, first.id, id);
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline restorePrimaryTrailingGap(const ProjectTimeline &timeline, const QString &id,
                                          double duration) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto last = map.segments().last();
    require(duration - last.sourceEnd() > epsilon, "结尾没有可恢复的源素材。");
    requireNewId(map, id);
    auto result = timeline;
    auto segments = authored(map);
    segments.append({id, last.sourceEnd(), duration - last.sourceEnd(), 1});
    result.sourceSequence.segments = segments;
    copyAudio(result, last.id, id);
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline mergeAdjacentPrimarySegments(const ProjectTimeline &timeline,
                                             const QString &previous, const QString &next,
                                             double duration) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto index = junctionIndex(map, previous, next);
    const auto &a = map.segments()[index];
    const auto &b = map.segments()[index + 1];
    require(!a.isFreezeFrame && !b.isFreezeFrame && !a.isExternalMedia() && !b.isExternalMedia() &&
                a.resolvedSourceId() == b.resolvedSourceId(),
            "无法合并不同录屏源的主片段。");
    require(std::abs(b.sourceStart - a.sourceEnd()) <= epsilon, "无法合并包含已删除素材的连接点。");
    require(std::abs(b.playbackRate - a.playbackRate) <= epsilon, "无法合并播放速度不同的主片段。");
    const auto audioA = timeline.primarySegmentAudioOverrides.value(previous),
               audioB = timeline.primarySegmentAudioOverrides.value(next);
    require(audioA.systemVolume == audioB.systemVolume &&
                audioA.microphoneVolume == audioB.microphoneVolume &&
                audioA.isSystemMuted == audioB.isSystemMuted &&
                audioA.isMicrophoneMuted == audioB.isMicrophoneMuted,
            "无法合并音频设置不同的主片段。");
    auto result = timeline;
    auto segments = authored(map);
    segments[index].sourceDuration = b.sourceEnd() - a.sourceStart;
    segments.removeAt(index + 1);
    result.sourceSequence.segments = segments;
    result.primarySegmentAudioOverrides.remove(next);
    result.segmentSceneStyles.remove(next);
    result.segmentTransitions.remove(next);
    validateTimeline(result, duration);
    return result;
}
SeamActionAvailability inspectPrimarySeam(const ProjectTimeline &timeline, const QString &leftId,
                                          const QString &rightId, double fullSourceDuration) {
    SeamActionAvailability out;
    try {
        TimelineMap map(fullSourceDuration, timeline.sourceSequence.segments);
        const auto &segs = map.segments();
        qsizetype idx = -1;
        for (qsizetype i = 0; i + 1 < segs.size(); ++i) {
            if (segs[i].id == leftId && segs[i + 1].id == rightId) {
                idx = i;
                break;
            }
        }
        if (idx < 0)
            return out;
        const auto &a = segs[idx];
        const auto &b = segs[idx + 1];
        if (a.isFreezeFrame || b.isFreezeFrame || a.isExternalMedia() || b.isExternalMedia())
            return out;
        out.sameSource = (a.resolvedSourceId() == b.resolvedSourceId());
        if (!out.sameSource)
            return out;
        const double gap = b.sourceStart - a.sourceEnd();
        if (gap > epsilon) {
            out.canRecoverGap = true;
            out.gapDuration = gap;
        } else if (std::abs(gap) <= epsilon && std::abs(b.playbackRate - a.playbackRate) <= epsilon) {
            const auto audioA = timeline.primarySegmentAudioOverrides.value(leftId);
            const auto audioB = timeline.primarySegmentAudioOverrides.value(rightId);
            out.canJoin = (audioA.systemVolume == audioB.systemVolume &&
                           audioA.microphoneVolume == audioB.microphoneVolume &&
                           audioA.isSystemMuted == audioB.isSystemMuted &&
                           audioA.isMicrophoneMuted == audioB.isMicrophoneMuted);
        }
    } catch (...) {
    }
    return out;
}
ProjectTimeline freezePrimarySegment(const ProjectTimeline &timeline, const QString &segmentId,
                                     double outputTime, double freezeDuration,
                                     const QString &freezeId, const QString &rightId,
                                     double duration) {
    validateTimeline(timeline, duration);
    TimelineMap map(duration, timeline.sourceSequence.segments);
    const auto index = indexOf(map, segmentId);
    const auto resolved = map.segments()[index];
    constexpr double boundaryTol = 0.002;
    require(std::isfinite(outputTime) && std::isfinite(freezeDuration) && freezeDuration > 0.01,
            "定格时长无效。");
    require(outputTime >= resolved.outputStart - boundaryTol &&
                outputTime <= resolved.outputEnd() + boundaryTol,
            "定格点必须位于目标主片段范围内。");
    requireNewId(map, freezeId);

    double resolvedTime = std::clamp(outputTime, resolved.outputStart, resolved.outputEnd());
    const bool atStart = resolvedTime <= resolved.outputStart + boundaryTol;
    const bool atEnd = !atStart && resolvedTime >= resolved.outputEnd() - boundaryTol;
    if (atStart)
        resolvedTime = resolved.outputStart;
    else if (atEnd)
        resolvedTime = resolved.outputEnd();

    const double frozenSource =
        resolved.isFreezeFrame
            ? resolved.sourceStart
            : std::clamp(resolved.sourceStart +
                             (resolvedTime - resolved.outputStart) * resolved.playbackRate,
                         0.0, duration);

    Segment hold = resolved;
    hold.id = freezeId;
    hold.sourceStart = frozenSource;
    hold.sourceDuration = freezeDuration;
    hold.playbackRate = 1.0;
    hold.isFreezeFrame = true;

    auto segments = authored(map);
    auto result = insertOutput(timeline, resolvedTime, freezeDuration);
    if (atStart) {
        segments.insert(index, hold);
    } else if (atEnd) {
        segments.insert(index + 1, hold);
    } else {
        requireNewId(map, rightId);
        require(rightId != freezeId, "定格片段与右侧片段 ID 不能重复。");
        const double leftSourceDur =
            (resolvedTime - resolved.outputStart) * resolved.playbackRate;
        const double rightSourceDur = std::max(segments[index].sourceDuration - leftSourceDur, epsilon);
        Segment right = segments[index];
        right.id = rightId;
        if (!resolved.isFreezeFrame)
            right.sourceStart += leftSourceDur;
        right.sourceDuration = rightSourceDur;
        segments[index].sourceDuration = std::max(leftSourceDur, epsilon);
        segments.insert(index + 1, hold);
        segments.insert(index + 2, right);
        copyAudio(result, resolved.id, rightId);
        if (timeline.segmentSceneStyles.contains(resolved.id))
            result.segmentSceneStyles.insert(rightId, timeline.segmentSceneStyles.value(resolved.id));
    }
    if (timeline.segmentSceneStyles.contains(resolved.id))
        result.segmentSceneStyles.insert(freezeId, timeline.segmentSceneStyles.value(resolved.id));
    result.sourceSequence.segments = segments;
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline freezeVideoOverlay(const ProjectTimeline &timeline, const QString &clipId,
                                   double outputTime, double freezeDuration,
                                   const QString &freezeId, const QString &rightId) {
    constexpr double boundaryTol = 0.002;
    require(std::isfinite(outputTime) && std::isfinite(freezeDuration) && freezeDuration > 0.01,
            "定格时长无效。");
    qsizetype idx = -1;
    for (qsizetype i = 0; i < timeline.videoClips.size(); ++i) {
        if (timeline.videoClips[i].id == clipId) {
            idx = i;
            break;
        }
    }
    require(idx >= 0, "未找到目标画中画视频片段。");
    const auto video = timeline.videoClips[idx];
    require(outputTime >= video.timing.startTime - boundaryTol &&
                outputTime <= video.timing.endTime() + boundaryTol,
            "定格点必须位于画中画视频片段范围内。");

    double clampedTime = std::clamp(outputTime, video.timing.startTime, video.timing.endTime());
    const bool atStart = clampedTime <= video.timing.startTime + boundaryTol;
    const bool atEnd = !atStart && clampedTime >= video.timing.endTime() - boundaryTol;
    if (atStart)
        clampedTime = video.timing.startTime;
    else if (atEnd)
        clampedTime = video.timing.endTime();

    const double frozenSource =
        video.isFreezeFrame
            ? video.sourceStart
            : std::max(video.sourceStart +
                           (clampedTime - video.timing.startTime) * video.playbackRate,
                       0.0);

    auto result = timeline;
    result.videoClips.removeAt(idx);
    if (!atStart) {
        auto left = video;
        left.timing.duration = clampedTime - video.timing.startTime;
        result.videoClips.push_back(left);
    }
    if (!atEnd) {
        auto right = video;
        right.id = rightId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper()
                                     : rightId;
        right.timing.startTime = clampedTime;
        right.timing.duration = video.timing.endTime() - clampedTime;
        if (!video.isFreezeFrame)
            right.sourceStart = frozenSource;
        result.videoClips.push_back(right);
    }
    const qint64 layer = video.layerIndex;
    for (auto &c : result.videoClips)
        if (c.layerIndex == layer && c.timing.startTime >= clampedTime - 1e-9)
            c.timing.startTime += freezeDuration;
    for (auto &c : result.animationClips)
        if (c.layerIndex == layer && c.timing.startTime >= clampedTime - 1e-9)
            c.timing.startTime += freezeDuration;
    for (auto &c : result.stickerClips)
        if (c.layerIndex == layer && c.timing.startTime >= clampedTime - 1e-9)
            c.timing.startTime += freezeDuration;

    auto hold = video;
    hold.id = freezeId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper()
                                 : freezeId;
    hold.timing = OverlayTiming{clampedTime, freezeDuration};
    hold.sourceStart = frozenSource;
    hold.playbackRate = 1.0;
    hold.isFreezeFrame = true;
    hold.isMuted = true;
    hold.volume = 0.0;
    hold.videoAudio.reset();
    result.videoClips.push_back(hold);
    return result;
}
ProjectTimeline resizeVideoOverlayFreeze(const ProjectTimeline &timeline, const QString &clipId,
                                         double newDuration) {
    require(std::isfinite(newDuration) && newDuration > 0.01, "定格时长无效。");
    qsizetype idx = -1;
    for (qsizetype i = 0; i < timeline.videoClips.size(); ++i) {
        if (timeline.videoClips[i].id == clipId && timeline.videoClips[i].isFreezeFrame) {
            idx = i;
            break;
        }
    }
    require(idx >= 0, "未找到目标画中画定格片段。");
    const auto hold = timeline.videoClips[idx];
    const double delta = newDuration - hold.timing.duration;
    const double oldEnd = hold.timing.endTime();
    const qint64 layer = hold.layerIndex;
    auto result = timeline;
    for (qsizetype i = 0; i < result.videoClips.size(); ++i)
        if (i != idx && result.videoClips[i].layerIndex == layer &&
            result.videoClips[i].timing.startTime >= oldEnd - 1e-9)
            result.videoClips[i].timing.startTime += delta;
    for (auto &c : result.animationClips)
        if (c.layerIndex == layer && c.timing.startTime >= oldEnd - 1e-9)
            c.timing.startTime += delta;
    for (auto &c : result.stickerClips)
        if (c.layerIndex == layer && c.timing.startTime >= oldEnd - 1e-9)
            c.timing.startTime += delta;
    result.videoClips[idx].timing.duration = newDuration;
    return result;
}
} // namespace dogsc
