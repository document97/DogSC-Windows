// Translated from RecorderCore/MediaTimeline.swift and TimelineMediaPlan.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Primitives.h"
#include "ProjectPointerTrack.h"
namespace dogsc {
struct MediaReference {
    bool operator==(const MediaReference &) const = default;
    QString relativePath;
    double startOffset = 0, sourceStartTime = 0;
    std::optional<double> sourceTimeScale, sourceEndTime;
    QVector<SyncAnchor> syncAnchors;
    void normalize();
};
struct MediaManifest {
    bool operator==(const MediaManifest &) const = default;
    MediaReference screen;
    std::optional<MediaReference> camera, microphone, pointerEvents;
};
class MediaSyncAnchorCurve {
  public:
    explicit MediaSyncAnchorCurve(QVector<SyncAnchor> anchors);
    double offset(double sourceTime) const;

  private:
    QVector<SyncAnchor> m_anchors;
};
struct MediaTimelinePlacement {
    double timelineStart = 0, sourceStart = 0, playableDuration = 0, sourceTimeScale = 1;
    MediaTimelinePlacement(const MediaReference &reference, double availableStart,
                           double availableDuration, double timelineDuration);
    double sourceEnd() const {
        return sourceStart + playableDuration * sourceTimeScale;
    }
    double timelineEnd() const {
        return timelineStart + playableDuration;
    }
    std::optional<double> sourceTime(double timelineTime) const;
    std::optional<double> timelineTime(double sourceTime) const;
};
struct TimelineMediaSlice {
    QString id, segmentId;
    double outputStart = 0, sourceStart = 0, duration = 0, sourceTimeScale = 1;
    QString sourcePathOverride;
    bool isFreezeFrame = false;
    bool operator==(const TimelineMediaSlice &) const = default;
    double outputEnd() const {
        return outputStart + duration;
    }
    double sourceEnd() const {
        return sourceStart + duration * sourceTimeScale;
    }
    std::optional<double> sourceTime(double outputTime) const;
};
class TimelineMediaPlan {
  public:
    explicit TimelineMediaPlan(const TimelineMap &primary);
    TimelineMediaPlan(const TimelineMap &map, const MediaTimelinePlacement &auxiliary,
                      const QVector<SyncAnchor> &anchors = {},
                      std::optional<MediaTimeRange> available = std::nullopt,
                      bool includeFreezeFrames = false);
    double outputDuration() const {
        return m_duration;
    }
    double playableDuration() const;
    const QVector<TimelineMediaSlice> &slices() const {
        return m_slices;
    }
    QVector<TimelineMediaSlice> &mutableSlices() {
        return m_slices;
    }
    std::optional<TimelineMediaSlice> slice(double outputTime) const;
    std::optional<double> sourceTime(double outputTime) const;
    bool contains(double outputTime) const {
        return sourceTime(outputTime).has_value();
    }
    static bool sameBoundary(double lhs, double rhs);
    bool operator==(const TimelineMediaPlan &) const = default;

  private:
    double m_duration = 0;
    QVector<TimelineMediaSlice> m_slices;
};
// Inventory is resolved by the platform before constructing this shared clock.
// Preview and export consume these plans, never recompute cut/placement offsets.
struct ProjectTimelineMediaPlan {
    TimelineMap timeline;
    TimelineMediaPlan primary;
    std::optional<TimelineMediaPlan> systemAudio, camera, microphone;
    ProjectPointerTrack pointer;
    double primarySourceTimeOffset;
    ProjectTimelineMediaPlan(std::optional<QVector<Segment>> sequence,
                             std::optional<MediaManifest> media, MediaTimeRange primaryRange,
                             std::optional<MediaTimeRange> systemRange = std::nullopt,
                             std::optional<MediaTimeRange> cameraRange = std::nullopt,
                             std::optional<MediaTimeRange> microphoneRange = std::nullopt,
                             QVector<PointerEvent> pointerEvents = {},
                             const QHash<QString, double> &additionalSourceDurations = {},
                             std::optional<double> cameraClockTransition = std::nullopt);
};
} // namespace dogsc
