// ProjectTimelineEditing.swift and ProjectTimelineRetime.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectValidator.h"
namespace dogsc {
ProjectTimeline materializedTimeline(const ProjectTimeline &, double fullSourceDuration);
ProjectTimeline settingSegmentAudio(const ProjectTimeline &, const QString &segmentId,
                                    const PrimarySegmentAudioOverrides &);
ProjectTimeline splitPrimarySegment(const ProjectTimeline &, double outputTime,
                                    const QString &newRightId, double fullSourceDuration);
ProjectTimeline settingPlaybackRate(const ProjectTimeline &, const QString &segmentId,
                                    double requestedRate, double fullSourceDuration);
enum class RecordingSegmentTrimEdge { left, right };
ProjectTimeline trimPrimarySegment(const ProjectTimeline &, const QString &segmentId,
                                   RecordingSegmentTrimEdge, double outputTime,
                                   double fullSourceDuration,
                                   double defaultTransitionDuration = .7);
ProjectTimeline removePrimarySegment(const ProjectTimeline &, const QString &segmentId,
                                     double fullSourceDuration,
                                     double defaultTransitionDuration = .7);
ProjectTimeline movePrimarySegment(const ProjectTimeline &, const QString &segmentId,
                                   qsizetype requestedIndex, double fullSourceDuration);
ProjectTimeline restorePrimaryGap(const ProjectTimeline &, const QString &previousId,
                                  const QString &nextId, const QString &restoredId,
                                  double fullSourceDuration);
ProjectTimeline restorePrimaryLeadingGap(const ProjectTimeline &, const QString &restoredId,
                                         double fullSourceDuration);
ProjectTimeline restorePrimaryTrailingGap(const ProjectTimeline &, const QString &restoredId,
                                          double fullSourceDuration);
ProjectTimeline mergeAdjacentPrimarySegments(const ProjectTimeline &, const QString &previousId,
                                             const QString &nextId, double fullSourceDuration);
struct SeamActionAvailability {
    bool operator==(const SeamActionAvailability &) const = default;
    bool sameSource = false;
    bool canJoin = false;
    bool canRecoverGap = false;
    double gapDuration = 0.0;
};
SeamActionAvailability inspectPrimarySeam(const ProjectTimeline &, const QString &leftId,
                                          const QString &rightId, double fullSourceDuration);
ProjectTimeline repairingPersistedRippleTransitions(const ProjectTimeline &,
                                                    double defaultTransitionDuration = .7);
ProjectTimeline insertingScreenMotion(const ProjectTimeline &, const ScreenMotionClip &);
ProjectTimeline removingScreenMotion(const ProjectTimeline &, const QString &id,
                                     double defaultReturn = .7);
ProjectTimeline replacingScreenMotion(const ProjectTimeline &, const QString &id,
                                      const ScreenMotionClip &);
ProjectTimeline insertingCameraMotion(const ProjectTimeline &, const CameraMotionClip &);
ProjectTimeline removingCameraMotion(const ProjectTimeline &, const QString &id,
                                     double defaultReturn = .7);
ProjectTimeline replacingCameraMotion(const ProjectTimeline &, const QString &id,
                                      const CameraMotionClip &);
ProjectTimeline appendPrimarySegment(const ProjectTimeline &, const Segment &newSegment,
                                     double fullSourceDuration);
ProjectTimeline freezePrimarySegment(const ProjectTimeline &, const QString &segmentId,
                                     double outputTime, double freezeDuration,
                                     const QString &freezeId, const QString &rightId,
                                     double fullSourceDuration);
ProjectTimeline freezeVideoOverlay(const ProjectTimeline &, const QString &clipId,
                                   double outputTime, double freezeDuration,
                                   const QString &freezeId, const QString &rightId);
ProjectTimeline resizeVideoOverlayFreeze(const ProjectTimeline &, const QString &clipId,
                                         double newDuration);
} // namespace dogsc
