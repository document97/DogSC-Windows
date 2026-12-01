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
QVector<Segment> authored(const TimelineMap &map) {
    QVector<Segment> segments;
    for (const auto &s : map.segments())
        segments.push_back(static_cast<const Segment &>(s));
    return segments;
}
struct RateTransform {
    double start, oldEnd, newEnd, insideScale;
    double map(double time) const {
        if (!std::isfinite(time) || time <= start)
            return time;
        if (time >= oldEnd)
            return time + newEnd - oldEnd;
        return start + (time - start) * insideScale;
    }
};
template <class Clip> void repairTransitionOverlap(QVector<Clip> &clips) {
    for (qsizetype i = 1; i < clips.size(); ++i) {
        const auto &p = clips[i - 1].timing;
        auto &n = clips[i].timing;
        const bool touches = n.startTime - p.endTime() <= zoomAdjacencyTolerance,
                   clears = n.startTime >= p.effectEndTime() - .0001;
        if (n.startTime < p.endTime() - .0001 || (!touches && !clears))
            n.startTime = n.startTime < p.endTime() ? p.endTime() : p.effectEndTime();
    }
}
template <class Clip> void sortTimed(QVector<Clip> &clips) {
    std::stable_sort(clips.begin(), clips.end(), [](const auto &a, const auto &b) {
        return a.timing.startTime == b.timing.startTime ? a.id.toUpper() < b.id.toUpper()
                                                        : a.timing.startTime < b.timing.startTime;
    });
}
template <class Clip> void insertMotion(QVector<Clip> &clips, const Clip &clip) {
    require(
        std::none_of(clips.cbegin(), clips.cend(), [&](const auto &c) { return c.id == clip.id; }),
        "运镜轨道中存在重复片段。");
    clips.push_back(clip);
    sortTimed(clips);
}
template <class Clip>
void replaceMotion(QVector<Clip> &clips, const QString &id, const Clip &clip) {
    require(id == clip.id, "替换运镜片段的标识不匹配。");
    const auto it =
        std::find_if(clips.begin(), clips.end(), [&](const auto &c) { return c.id == id; });
    require(it != clips.end(), "找不到要替换的运镜片段。");
    *it = clip;
    sortTimed(clips);
}
template <class Clip> void removeMotion(QVector<Clip> &clips, const QString &id, double fallback) {
    sortTimed(clips);
    const auto it =
        std::find_if(clips.begin(), clips.end(), [&](const auto &c) { return c.id == id; });
    require(it != clips.end(), "找不到要删除的运镜片段。");
    const qsizetype removedIndex = it - clips.begin();
    clips.erase(it);
    if (removedIndex == 0)
        return;
    auto &timing = clips[removedIndex - 1].timing;
    const auto original = timing;
    auto edited = timing;
    edited.preserveTransitionIntent(fallback);
    const double requested = edited.requestedReturnDuration(fallback);
    const double available = removedIndex < clips.size()
                                 ? clips[removedIndex].timing.startTime - edited.endTime()
                                 : requested;
    if (available > zoomAdjacencyTolerance) {
        edited.returnDuration = std::min(requested, std::max(available, 0.0));
        if (edited.returnDuration > original.returnDuration + .000001)
            edited.returnProgressOffset = 0;
        timing = edited;
    }
}
} // namespace
ProjectTimeline materializedTimeline(const ProjectTimeline &t, double duration) {
    validateTimeline(t, duration);
    TimelineMap map(duration, t.sourceSequence.segments);
    auto result = t;
    result.sourceSequence.segments = authored(map);
    validateTimeline(result);
    return result;
}
ProjectTimeline settingSegmentAudio(const ProjectTimeline &t, const QString &id,
                                    const PrimarySegmentAudioOverrides &overrides) {
    bool exists = false;
    if (t.sourceSequence.segments) {
        for (const auto &s : *t.sourceSequence.segments)
            exists |= s.id == id;
    } else
        exists = id == "00000000-0000-4000-8000-000000000001";
    require(exists, "找不到要编辑的主片段。");
    auto result = t;
    if (overrides.isEmpty())
        result.primarySegmentAudioOverrides.remove(id);
    else
        result.primarySegmentAudioOverrides[id] = overrides;
    validateTimeline(result);
    return result;
}
ProjectTimeline splitPrimarySegment(const ProjectTimeline &t, double time, const QString &newId,
                                    double duration) {
    validateTimeline(t, duration);
    TimelineMap map(duration, t.sourceSequence.segments);
    const auto resolved = map.segmentAt(time);
    require(std::isfinite(time) && resolved && time > resolved->outputStart + epsilon &&
                time < resolved->outputEnd() - epsilon,
            "拆分点必须位于主录屏片段内部。");
    auto segments = authored(map);
    require(std::none_of(segments.cbegin(), segments.cend(),
                         [&](const auto &s) { return s.id == newId; }),
            "主片段数据重复，无法继续编辑。");
    const auto it = std::find_if(segments.begin(), segments.end(),
                                 [&](const auto &s) { return s.id == resolved->id; });
    require(it != segments.end(), "找不到要编辑的主片段。");
    const qsizetype index = it - segments.begin();
    const double sourceOffset = (time - resolved->outputStart) * resolved->playbackRate;
    segments[index].sourceDuration = sourceOffset;
    Segment right = static_cast<const Segment &>(*resolved);
    right.id = newId;
    right.sourceStart = resolved->sourceStart + sourceOffset;
    right.sourceDuration = resolved->sourceDuration - sourceOffset;
    segments.insert(index + 1, right);
    auto result = t;
    result.sourceSequence.segments = segments;
    if (t.primarySegmentAudioOverrides.contains(resolved->id)) {
        auto ov = t.primarySegmentAudioOverrides[resolved->id];
        // A detached attachment belongs to the original segment ID; keep gain/mute on split right.
        ov.videoAudio.reset();
        if (!ov.isEmpty())
            result.primarySegmentAudioOverrides[newId] = ov;
    }
    if (t.segmentSceneStyles.contains(resolved->id))
        result.segmentSceneStyles[newId] = t.segmentSceneStyles[resolved->id];
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline settingPlaybackRate(const ProjectTimeline &t, const QString &id, double requested,
                                    double duration) {
    validateTimeline(t, duration);
    TimelineMap map(duration, t.sourceSequence.segments);
    const auto found = std::find_if(map.segments().cbegin(), map.segments().cend(),
                                    [&](const auto &s) { return s.id == id; });
    require(found != map.segments().cend(), "找不到要编辑的主片段。");
    const auto resolved = *found;
    const double rate = std::clamp(std::isfinite(requested) ? requested : 1.0, 1.0, 100.0);
    if (std::abs(rate - resolved.playbackRate) <= epsilon)
        return t;
    auto result = t;
    auto segments = authored(map);
    for (auto &s : segments)
        if (s.id == id)
            s.playbackRate = rate;
    result.sourceSequence.segments = segments;
    const RateTransform transform{resolved.outputStart, resolved.outputEnd(),
                                  resolved.outputStart + resolved.sourceDuration / rate,
                                  resolved.playbackRate / rate};
    for (auto &c : result.zoomClips) {
        const double authoredDuration = c.duration();
        c.startTime = transform.map(c.startTime);
        c.endTime = c.startTime + authoredDuration;
    }
    for (qsizetype i = 1; i < result.zoomClips.size(); ++i) {
        const auto &p = result.zoomClips[i - 1];
        auto &n = result.zoomClips[i];
        if (!(n.startTime >= p.endTime - .0001 &&
              (n.startTime - p.endTime <= zoomAdjacencyTolerance ||
               n.startTime >= p.effectEndTime() - .0001))) {
            const double authoredDuration = n.duration();
            n.startTime = n.startTime < p.endTime ? p.endTime : p.effectEndTime();
            n.endTime = n.startTime + authoredDuration;
        }
    }
    for (auto &c : result.screenMotionClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    repairTransitionOverlap(result.screenMotionClips);
    for (auto &c : result.cameraMotionClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    repairTransitionOverlap(result.cameraMotionClips);
    for (auto &c : result.mosaicClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    for (auto &c : result.stickerClips) {
        c.timing.startTime = transform.map(c.timing.startTime);
        c.enterDuration = std::min(c.enterDuration, c.timing.duration);
        c.exitDuration = std::min(c.exitDuration, c.timing.duration);
    }
    for (auto &c : result.audioClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    for (auto &c : result.videoClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    for (auto &c : result.subtitleCues)
        c.timing.startTime = transform.map(c.timing.startTime);
    for (auto &c : result.animationClips)
        c.timing.startTime = transform.map(c.timing.startTime);
    std::stable_sort(result.zoomClips.begin(), result.zoomClips.end(),
                     [](const auto &a, const auto &b) {
                         return a.startTime == b.startTime ? a.id.toUpper() < b.id.toUpper()
                                                           : a.startTime < b.startTime;
                     });
    sortTimed(result.screenMotionClips);
    sortTimed(result.cameraMotionClips);
    sortTimed(result.mosaicClips);
    sortTimed(result.audioClips);
    sortTimed(result.videoClips);
    sortTimed(result.subtitleCues);
    sortTimed(result.animationClips);
    std::stable_sort(result.stickerClips.begin(), result.stickerClips.end(),
                     [](const auto &a, const auto &b) {
                         return a.layerIndex == b.layerIndex ? a.id.toUpper() < b.id.toUpper()
                                                             : a.layerIndex < b.layerIndex;
                     });
    validateTimeline(result, duration);
    return result;
}
ProjectTimeline insertingScreenMotion(const ProjectTimeline &t, const ScreenMotionClip &clip) {
    auto result = t;
    insertMotion(result.screenMotionClips, clip);
    validateTimeline(result);
    return result;
}
ProjectTimeline removingScreenMotion(const ProjectTimeline &t, const QString &id, double fallback) {
    auto result = t;
    removeMotion(result.screenMotionClips, id, fallback);
    validateTimeline(result);
    return result;
}
ProjectTimeline replacingScreenMotion(const ProjectTimeline &t, const QString &id,
                                      const ScreenMotionClip &clip) {
    auto result = t;
    replaceMotion(result.screenMotionClips, id, clip);
    validateTimeline(result);
    return result;
}
ProjectTimeline insertingCameraMotion(const ProjectTimeline &t, const CameraMotionClip &clip) {
    auto result = t;
    insertMotion(result.cameraMotionClips, clip);
    validateTimeline(result);
    return result;
}
ProjectTimeline removingCameraMotion(const ProjectTimeline &t, const QString &id, double fallback) {
    auto result = t;
    removeMotion(result.cameraMotionClips, id, fallback);
    validateTimeline(result);
    return result;
}
ProjectTimeline replacingCameraMotion(const ProjectTimeline &t, const QString &id,
                                      const CameraMotionClip &clip) {
    auto result = t;
    replaceMotion(result.cameraMotionClips, id, clip);
    validateTimeline(result);
    return result;
}
ProjectTimeline appendPrimarySegment(const ProjectTimeline &t, const Segment &newSegment,
                                     double fullSourceDuration) {
    auto result = materializedTimeline(t, fullSourceDuration);
    if (!result.sourceSequence.segments)
        result.sourceSequence.segments = QVector<Segment>{};
    result.sourceSequence.segments->push_back(newSegment);
    validateTimeline(result);
    return result;
}
ProjectTimeline repairingPersistedRippleTransitions(const ProjectTimeline &t, double fallback) {
    if (!t.sourceSequence.segments || t.sourceSequence.segments->size() <= 1)
        return t;
    QVector<double> junctions;
    double output = 0;
    const auto &segments = *t.sourceSequence.segments;
    for (qsizetype i = 0; i < segments.size(); ++i) {
        const auto &s = segments[i];
        output += s.sourceDuration / s.playbackRate;
        if (i + 1 < segments.size() &&
            segments[i + 1].sourceStart - (s.sourceStart + s.sourceDuration) > epsilon)
            junctions.push_back(output);
    }
    if (junctions.isEmpty())
        return t;
    const double safeDefault = std::max(fallback, 0.0);
    const auto broken = [&](double time) {
        return std::any_of(junctions.cbegin(), junctions.cend(), [&](double junction) {
            return std::abs(junction - time) <= zoomAdjacencyTolerance;
        });
    };
    auto result = t;
    std::stable_sort(result.zoomClips.begin(), result.zoomClips.end(),
                     [](const auto &a, const auto &b) {
                         return a.startTime == b.startTime ? a.id.toUpper() < b.id.toUpper()
                                                           : a.startTime < b.startTime;
                     });
    for (qsizetype i = 0; i < result.zoomClips.size(); ++i) {
        auto &c = result.zoomClips[i];
        const bool touches =
            i + 1 < result.zoomClips.size() &&
            std::abs(result.zoomClips[i + 1].startTime - c.endTime) <= zoomAdjacencyTolerance;
        if (!broken(c.endTime) || touches || c.exitDuration > epsilon ||
            c.exitProgressOffset < 1 - epsilon)
            continue;
        const double available = i + 1 < result.zoomClips.size()
                                     ? std::max(result.zoomClips[i + 1].startTime - c.endTime, 0.0)
                                     : safeDefault;
        c.exitDuration = std::min(safeDefault, available);
        c.exitProgressOffset = 0;
    }
    const auto repair = [&](auto &clips) {
        sortTimed(clips);
        for (qsizetype i = 0; i < clips.size(); ++i) {
            auto &timing = clips[i].timing;
            const bool touches = i + 1 < clips.size() &&
                                 std::abs(clips[i + 1].timing.startTime - timing.endTime()) <=
                                     zoomAdjacencyTolerance;
            if (!broken(timing.endTime()) || touches || timing.returnDuration > epsilon ||
                timing.returnProgressOffset < 1 - epsilon)
                continue;
            const double available =
                i + 1 < clips.size()
                    ? std::max(clips[i + 1].timing.startTime - timing.endTime(), 0.0)
                    : safeDefault;
            timing.returnDuration = std::min(safeDefault, available);
            timing.returnProgressOffset = 0;
        }
    };
    repair(result.screenMotionClips);
    repair(result.cameraMotionClips);
    return result;
}
} // namespace dogsc
