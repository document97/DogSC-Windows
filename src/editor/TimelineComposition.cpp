#include "TimelineComposition.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
QString compositionMessage(TimelineCompositionError::Kind kind, const QString &role) {
    using K = TimelineCompositionError::Kind;
    switch (kind) {
    case K::emptyPrimaryPlan: return "剪辑后的主录屏时间线为空，无法预览或导出。";
    case K::invalidSlice: return role + "片段的时间范围无效，无法准备预览。";
    case K::sliceOutsideSource: return role + "片段超出素材可用范围，请重新调整或还原该片段。";
    }
    return {};
}
TimelineCompositionTrack insert(const TimelineMediaPlan &plan, MediaTimeRange available,
                                double sourceTimeOffset, const QString &role) {
    using K = TimelineCompositionError::Kind;
    constexpr double epsilon = 1.0 / 120000.0;
    // Small tolerance for container/decoder duration probe drift at cut boundaries.
    constexpr double clampTolerance = 0.08;
    QVector<TimelineCompositionSegment> segments;
    for (const auto &slice : plan.slices()) {
        double sourceStart = sourceTimeOffset + slice.sourceStart;
        double sourceDuration = slice.isFreezeFrame ? 0.0 : slice.duration * slice.sourceTimeScale;
        double sourceEnd = sourceStart + sourceDuration;
        if (!std::isfinite(slice.outputStart) || !std::isfinite(sourceStart) ||
            !std::isfinite(slice.duration) || slice.outputStart < 0 || slice.duration <= 0)
            throw TimelineCompositionError(K::invalidSlice, role, slice.segmentId);
        if (slice.sourcePathOverride.isEmpty()) {
            if (sourceStart < available.start - clampTolerance ||
                sourceEnd > available.end() + clampTolerance)
                throw TimelineCompositionError(K::sliceOutsideSource, role, slice.segmentId);
            if (sourceStart < available.start) {
                sourceStart = available.start;
                sourceDuration = slice.isFreezeFrame ? 0.0 : std::max(sourceEnd - sourceStart, epsilon);
            }
            if (sourceEnd > available.end() && sourceEnd <= available.end() + clampTolerance) {
                sourceEnd = available.end();
                sourceDuration = slice.isFreezeFrame ? 0.0 : std::max(sourceEnd - sourceStart, epsilon);
            }
        }
        segments.push_back({slice.segmentId, slice.outputStart, slice.duration,
                            slice.sourcePathOverride.isEmpty() ? sourceStart : slice.sourceStart,
                            sourceDuration, slice.sourceTimeScale, slice.sourcePathOverride,
                            slice.isFreezeFrame});
    }
    return TimelineCompositionTrack(plan, sourceTimeOffset, std::move(segments));
}
std::optional<TimelineCompositionTrack> insertIfPresent(const std::optional<TimelineMediaPlan> &plan,
                                                        std::optional<MediaTimeRange> available,
                                                        const QString &role) {
    if (!plan || !available || plan->slices().isEmpty())
        return std::nullopt;
    return insert(*plan, *available, 0, role);
}
float gainAt(double time, float base, const QVector<TimelineSegmentAudioMixRange> &ranges,
             bool system) {
    // Half-open [start, end) spans matching v0.1.8 TimelineAudioGainProcessor.
    for (const auto &range : ranges) {
        if (range.start > time)
            break;
        if (time < range.start + range.duration)
            return system ? range.systemTrackVolume : range.microphoneTrackVolume;
    }
    return base;
}
float unitVolume(double value) {
    return float(std::min(std::max(value, 0.0), 1.0));
}
} // namespace

TimelineCompositionError::TimelineCompositionError(Kind kind, const QString &role,
                                                   const QString &segmentID)
    : std::runtime_error(compositionMessage(kind, role).toStdString()), m_kind(kind),
      m_role(role), m_segmentID(segmentID) {}

std::optional<double> TimelineCompositionTrack::sourceTime(double outputTime) const {
    if (const auto seg = segmentAt(outputTime)) {
        if (seg->isFreezeFrame)
            return seg->sourceStart;
        return seg->sourceStart +
               std::max(outputTime - seg->outputStart, 0.0) * seg->sourceTimeScale;
    }
    const auto time = m_plan.sourceTime(outputTime);
    if (!time)
        return std::nullopt;
    return *time + m_offset;
}

std::optional<TimelineCompositionSegment>
TimelineCompositionTrack::segmentAt(double outputTime) const {
    if (!std::isfinite(outputTime) || outputTime < 0)
        return std::nullopt;
    for (const auto &seg : m_segments) {
        if (outputTime >= seg.outputStart - 1e-9 &&
            outputTime < seg.outputStart + seg.outputDuration)
            return seg;
    }
    return std::nullopt;
}

float TimelineAudioMix::systemGain(double outputTime) const {
    return hasSystemAudio ? gainAt(outputTime, systemVolume, ranges, true) : 0;
}

float TimelineAudioMix::microphoneGain(double outputTime) const {
    return hasMicrophone ? gainAt(outputTime, microphoneVolume, ranges, false) : 0;
}

QVector<TimelineSegmentAudioMixRange> TimelineCompositionBundle::primarySegmentAudioMixRanges(
    const TimelineMap &timeline, const AudioStyle &audio,
    const QMap<QString, PrimarySegmentAudioOverrides> &overrides) const {
    QVector<TimelineSegmentAudioMixRange> ranges;
    for (const auto &segment : timeline.segments()) {
        const auto outputRange = MediaTimeRange::create(segment.outputStart, segment.outputDuration());
        if (!outputRange)
            continue;
        const auto o = overrides.value(segment.id);
        const bool detached = o.videoAudio && o.videoAudio->isDetached();
        const bool systemMuted = detached || o.isSystemMuted.value_or(audio.isSystemMuted);
        const bool microphoneMuted =
            detached || o.isMicrophoneMuted.value_or(audio.isMicrophoneMuted);
        const double systemVolume = systemMuted ? 0 : o.systemVolume.value_or(audio.systemVolume);
        const double microphoneVolume =
            microphoneMuted ? 0 : o.microphoneVolume.value_or(audio.microphoneVolume);
        ranges.push_back({segment.id, outputRange->start, outputRange->duration,
                          unitVolume(systemVolume), unitVolume(microphoneVolume)});
    }
    return ranges;
}

TimelineCompositionBundle buildTimelineComposition(const ProjectTimelineMediaPlan &plan,
                                                   MediaTimeRange primaryVideoRange,
                                                   std::optional<MediaTimeRange> systemAudioRange,
                                                   std::optional<MediaTimeRange> cameraRange,
                                                   std::optional<MediaTimeRange> microphoneRange) {
    const double duration = plan.primary.outputDuration();
    if (!std::isfinite(duration) || duration <= 0 || plan.primary.slices().isEmpty())
        throw TimelineCompositionError(TimelineCompositionError::Kind::emptyPrimaryPlan);
    TimelineCompositionBundle bundle{
        insert(plan.primary, primaryVideoRange, primaryVideoRange.start, "主轨画面")};
    bundle.systemAudio = insertIfPresent(plan.systemAudio, systemAudioRange, "系统声音");
    bundle.microphone = insertIfPresent(plan.microphone, microphoneRange, "麦克风");
    bundle.camera = insertIfPresent(plan.camera, cameraRange, "摄像头");
    bundle.requiresAudioTimePitchProcessing =
        std::any_of(plan.primary.slices().cbegin(), plan.primary.slices().cend(),
                    [](const auto &slice) { return std::abs(slice.sourceTimeScale - 1) > 0.000001; });
    return bundle;
}

std::optional<TimelineCompositionTrack>
buildTimelineCameraComposition(const std::optional<TimelineMediaPlan> &plan,
                               std::optional<MediaTimeRange> cameraRange) {
    return insertIfPresent(plan, cameraRange, "摄像头");
}

std::optional<TimelineAudioMix>
timelineAudioMix(const TimelineCompositionBundle &bundle, const TimelineMap &timeline,
                 const AudioStyle &audio,
                 const QMap<QString, PrimarySegmentAudioOverrides> &overrides) {
    if (!bundle.systemAudio && !bundle.microphone)
        return std::nullopt;
    TimelineAudioMix mix;
    mix.hasSystemAudio = bundle.systemAudio.has_value();
    mix.hasMicrophone = bundle.microphone.has_value();
    mix.systemVolume = audio.isSystemMuted ? 0 : unitVolume(audio.systemVolume);
    mix.microphoneVolume = audio.isMicrophoneMuted ? 0 : unitVolume(audio.microphoneVolume);
    for (const auto &range : bundle.primarySegmentAudioMixRanges(timeline, audio, overrides))
        if (std::isfinite(range.start) && std::isfinite(range.duration) && range.duration > 0)
            mix.ranges.push_back(range);
    std::stable_sort(mix.ranges.begin(), mix.ranges.end(),
                     [](const auto &lhs, const auto &rhs) { return lhs.start < rhs.start; });
    mix.requiresTimePitchProcessing = bundle.requiresAudioTimePitchProcessing;
    return mix;
}
} // namespace dogsc
