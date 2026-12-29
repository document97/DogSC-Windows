// RecorderCore/RecordingHandoff.swift port for cross-recording motion handoff
// and cut zoom-jump prevention. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once

#include "CompositionScene.h"
#include "RecorderProject.h"
#include "ScreenMotion.h"
#include "Timeline.h"
#include "Zoom.h"
#include <optional>

namespace dogsc {

struct RecordingSegmentBoundary {
    double start = 0.0;
    std::optional<ResolvedSegment> previous;
    std::optional<ResolvedSegment> current;

    bool changesRecording() const {
        if (!previous || !current)
            return false;
        if (previous->isExternalMedia() || current->isExternalMedia())
            return false;
        return previous->resolvedSourceId() != current->resolvedSourceId();
    }

    bool carriesFraming(const ZoomTrack &zooms, const ScreenMotionTrack &spatial) const;
};

RecordingSegmentBoundary recordingSegmentBoundaryAt(const ProjectTimeline &timeline,
                                                    double outputTime);

struct RecordingHandoffResult {
    bool applied = false;
    double handoffProgress = 1.0;
    double handoffDuration = 0.0;
    CompositionRect finalRect;
    ZoomViewportTransform viewport;
    double finalCornerRadius = 0.0;
    double finalBorderWidth = 0.0;
};

// Smoothly bridges screen framing across a cut between two different recording
// sources so that active zoom exits or adjacent zooms never snap or jump in scale
// at the recording boundary.
std::optional<RecordingHandoffResult> evaluateCrossSourceZoomHandoff(
    const RecorderProject &rawProject, double time, const ScreenSceneEvaluation &currentScreen,
    double canvasWidth, double canvasHeight, double sourceAspectRatio,
    const std::optional<double> &cameraAspectRatio, double styleScale, const ZoomTrack &zoomTrack,
    const ScreenMotionTrack &screenMotionTrack, const CameraMotionTrack *cameraMotionTrack,
    double fullSourceDuration = 0.0);

} // namespace dogsc
