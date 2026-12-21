// DogSCApp/TimelineCompositionBuilder.swift without AVFoundation: the
// validated per-role slice tables that AVMutableComposition tracks hold, and
// the preview/export audio mix. Windows preview and export read these tables.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/MediaTimeline.h"
#include "core/ProjectStyle.h"
#include "core/ProjectTimeline.h"
#include <QMap>
#include <stdexcept>
namespace dogsc {
class TimelineCompositionError : public std::runtime_error {
  public:
    // AVFoundation's cannotCreateTrack / insertionFailed have no Windows source.
    enum class Kind { emptyPrimaryPlan, invalidSlice, sliceOutsideSource };
    TimelineCompositionError(Kind, const QString &role = {}, const QString &segmentID = {});
    Kind kind() const {
        return m_kind;
    }
    QString role() const {
        return m_role;
    }
    QString segmentID() const {
        return m_segmentID;
    }

  private:
    Kind m_kind;
    QString m_role, m_segmentID;
};

// One inserted (and possibly time-scaled) source range on the output clock.
struct TimelineCompositionSegment {
    QString segmentID;
    double outputStart = 0, outputDuration = 0;
    double sourceStart = 0, sourceDuration = 0; // the media file's own clock
    double sourceTimeScale = 1;
    QString sourcePathOverride; // empty = track's default source file
    bool isFreezeFrame = false;
    bool operator==(const TimelineCompositionSegment &) const = default;
};
class TimelineCompositionTrack {
  public:
    TimelineCompositionTrack(TimelineMediaPlan plan, double sourceTimeOffset,
                             QVector<TimelineCompositionSegment> segments)
        : m_plan(std::move(plan)), m_offset(sourceTimeOffset), m_segments(std::move(segments)) {}
    const QVector<TimelineCompositionSegment> &segments() const {
        return m_segments;
    }
    // The file time shown at an output time; nothing inside a gap.
    std::optional<double> sourceTime(double outputTime) const;
    // The composition segment covering an output time, if any.
    std::optional<TimelineCompositionSegment> segmentAt(double outputTime) const;
    bool operator==(const TimelineCompositionTrack &) const = default;

  private:
    TimelineMediaPlan m_plan;
    double m_offset = 0;
    QVector<TimelineCompositionSegment> m_segments;
};

struct TimelineSegmentAudioMixRange {
    QString segmentID;
    double start = 0, duration = 0;
    float systemTrackVolume = 0, microphoneTrackVolume = 0;
    bool operator==(const TimelineSegmentAudioMixRange &) const = default;
};

// AVAudioMix: a base volume per input, then constant ramps per primary
// segment. A ramp's volume holds until the next ramp.
struct TimelineAudioMix {
    bool hasSystemAudio = false, hasMicrophone = false;
    float systemVolume = 0, microphoneVolume = 0;
    QVector<TimelineSegmentAudioMixRange> ranges; // valid, non-empty, by start
    bool requiresTimePitchProcessing = false;
    float systemGain(double outputTime) const;
    float microphoneGain(double outputTime) const;
    bool operator==(const TimelineAudioMix &) const = default;
};

struct TimelineCompositionBundle {
    TimelineCompositionTrack primaryVideo;
    std::optional<TimelineCompositionTrack> systemAudio, microphone, camera;
    // Cut-only 1x edits stay sample-accurate joins; only genuinely retimed
    // primary slices go through a time-pitch processor.
    bool requiresAudioTimePitchProcessing = false;
    QVector<TimelineSegmentAudioMixRange>
    primarySegmentAudioMixRanges(const TimelineMap &timeline, const AudioStyle &,
                                 const QMap<QString, PrimarySegmentAudioOverrides> &) const;
    bool operator==(const TimelineCompositionBundle &) const = default;
};

TimelineCompositionBundle buildTimelineComposition(const ProjectTimelineMediaPlan &,
                                                   MediaTimeRange primaryVideoRange,
                                                   std::optional<MediaTimeRange> systemAudioRange,
                                                   std::optional<MediaTimeRange> cameraRange,
                                                   std::optional<MediaTimeRange> microphoneRange);
// The camera-only rebuild used by the interactive sync editor.
std::optional<TimelineCompositionTrack>
buildTimelineCameraComposition(const std::optional<TimelineMediaPlan> &,
                               std::optional<MediaTimeRange> cameraRange);
// previewAudioMix / the export mix; nothing when neither audio track exists.
std::optional<TimelineAudioMix>
timelineAudioMix(const TimelineCompositionBundle &, const TimelineMap &, const AudioStyle &,
                 const QMap<QString, PrimarySegmentAudioOverrides> &);
} // namespace dogsc
