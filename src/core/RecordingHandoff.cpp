#include "RecordingHandoff.h"
#include <algorithm>
#include <cmath>

namespace dogsc {

namespace {

constexpr double kBoundaryEpsilon = 1e-6;
constexpr double kBoundaryProbeOffset = 1e-4;
constexpr double kMaxHandoffSeconds = 0.36;

double smoothStep(double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

QVector<ResolvedSegment> resolveEditedSegments(const ProjectTimeline &timeline) {
    QVector<ResolvedSegment> out;
    if (!timeline.sourceSequence.segments)
        return out;
    double cursor = 0.0;
    for (const Segment &seg : *timeline.sourceSequence.segments) {
        if (seg.sourceDuration <= 0.0 || seg.playbackRate <= 0.0)
            continue;
        ResolvedSegment resolved;
        static_cast<Segment &>(resolved) = seg;
        resolved.outputStart = cursor;
        cursor += resolved.outputDuration();
        out.push_back(std::move(resolved));
    }
    return out;
}

double zoomHandoffDuration(const ZoomClip &clip, const MotionStyle &motion) {
    const double enter =
        clip.enterDuration > 0.001 ? clip.enterDuration : motion.defaultZoomTransitionDuration;
    return std::min({kMaxHandoffSeconds, clip.duration(), enter});
}

} // namespace

bool RecordingSegmentBoundary::carriesFraming(const ZoomTrack &zooms,
                                              const ScreenMotionTrack &spatial) const {
    if (const auto z = zooms.activeClip(start)) {
        if (start < z->endTime - kBoundaryEpsilon &&
            (z->startTime < start - kBoundaryEpsilon || zooms.adjacentPrevious(*z).has_value())) {
            return true;
        }
    }
    if (const auto pose = spatial.activeClip(start)) {
        if (start < pose->timing.endTime() - kBoundaryEpsilon &&
            (pose->timing.startTime < start - kBoundaryEpsilon ||
             spatial.adjacentPrevious(*pose).has_value())) {
            return true;
        }
    }
    return false;
}

RecordingSegmentBoundary recordingSegmentBoundaryAt(const ProjectTimeline &timeline,
                                                    double outputTime) {
    RecordingSegmentBoundary boundary;
    const auto segments = resolveEditedSegments(timeline);
    if (segments.isEmpty())
        return boundary;
    const double t = std::isfinite(outputTime) ? std::max(outputTime, 0.0) : 0.0;
    for (int i = 0; i < segments.size(); ++i) {
        const auto &seg = segments[i];
        const bool isLast = (i + 1 == segments.size());
        if (t < seg.outputEnd() - kBoundaryEpsilon || isLast) {
            boundary.start = seg.outputStart;
            boundary.current = seg;
            if (i > 0)
                boundary.previous = segments[i - 1];
            return boundary;
        }
    }
    return boundary;
}

std::optional<RecordingHandoffResult> evaluateCrossSourceZoomHandoff(
    const RecorderProject &rawProject, double time, const ScreenSceneEvaluation &currentScreen,
    double canvasWidth, double canvasHeight, double sourceAspectRatio,
    const std::optional<double> &cameraAspectRatio, double styleScale, const ZoomTrack &zoomTrack,
    const ScreenMotionTrack &screenMotionTrack, const CameraMotionTrack *cameraMotionTrack,
    double fullSourceDuration) {
    const auto boundary = recordingSegmentBoundaryAt(rawProject.timeline, time);
    if (!boundary.changesRecording() || !boundary.previous || !boundary.current)
        return std::nullopt;

    const double elapsedSinceCut = time - boundary.start;
    if (elapsedSinceCut < -kBoundaryEpsilon)
        return std::nullopt;

    const auto &prior = *boundary.previous;
    const auto &current = *boundary.current;
    const double probeTime =
        std::max(0.0, boundary.start - std::min(prior.outputDuration() * 0.5, kBoundaryProbeOffset));
    const auto priorResolved = rawProject.resolvedSceneAt(probeTime, fullSourceDuration);
    const auto outgoingComposition = evaluateComposition(
        priorResolved.project, probeTime, canvasWidth, canvasHeight, sourceAspectRatio,
        cameraAspectRatio, styleScale, std::nullopt, std::nullopt, false, &zoomTrack,
        &screenMotionTrack, cameraMotionTrack, std::nullopt, std::nullopt);
    const auto &outgoing = outgoingComposition.screen;

    // Case 1: Zoom return / exit crossing a recording cut — interpolate remaining return
    // curve smoothly in canvas pixels toward currentScreen.baseRect without resetting or jumping.
    const double weight = std::clamp(currentScreen.zoom.framingProgress, 0.0, 1.0);
    const double atCut = std::clamp(outgoing.zoom.framingProgress, 0.0, 1.0);
    const auto activeZoom = zoomTrack.activeClip(time);
    const bool isZoomReturnAcrossCut =
        (!activeZoom.has_value() || activeZoom->startTime < boundary.start - kBoundaryEpsilon) &&
        weight > 1e-6 && atCut > 1e-6;

    if (isZoomReturnAcrossCut) {
        const double remaining = std::clamp(weight / atCut, 0.0, 1.0);
        const auto &from = outgoing.finalRect;
        const auto &rest = currentScreen.baseRect;
        auto lerp = [remaining](double oldVal, double restVal) {
            return restVal + (oldVal - restVal) * remaining;
        };
        CompositionRect rect{lerp(from.x, rest.x), lerp(from.y, rest.y),
                             std::max(1.0, lerp(from.width, rest.width)),
                             std::max(1.0, lerp(from.height, rest.height))};
        const double restW = std::max(rest.width, 1.0);
        const double restH = std::max(rest.height, 1.0);
        const double curZoom = std::max(currentScreen.viewport.scale, 1e-4);
        RecordingHandoffResult res;
        res.applied = true;
        res.handoffProgress = 1.0 - remaining;
        res.handoffDuration = std::min(kMaxHandoffSeconds, current.outputDuration());
        res.finalRect = rect;
        res.finalCornerRadius =
            lerp(outgoing.finalCornerRadius, currentScreen.finalCornerRadius / curZoom);
        res.finalBorderWidth =
            lerp(outgoing.finalBorderWidth, currentScreen.finalBorderWidth / curZoom);
        res.viewport.scale = std::min(rect.width / restW, rect.height / restH);
        res.viewport.translation = {
            (rect.x + rect.width * 0.5 - (rest.x + rest.width * 0.5)) / restW,
            (rect.y + rect.height * 0.5 - (rest.y + rest.height * 0.5)) / restH};
        return res;
    }

    // Case 2: Adjacent zoom starting at the cut or unzoomed cut from a zoomed prior recording —
    // ease smoothly over handoffDur so scale never snaps abruptly on the first frame of the new clip.
    double handoffDur = std::min(kMaxHandoffSeconds, current.outputDuration());
    if (activeZoom && std::abs(activeZoom->startTime - boundary.start) < 0.02) {
        handoffDur = std::min(handoffDur, zoomHandoffDuration(*activeZoom, rawProject.motion));
    }
    if (handoffDur <= 1e-4 || elapsedSinceCut >= handoffDur)
        return std::nullopt;

    const double scaleDelta =
        std::abs(outgoing.viewport.scale - currentScreen.viewport.scale);
    const bool needsSmoothHandoff = scaleDelta > 0.04 || atCut > 0.02;
    if (!needsSmoothHandoff)
        return std::nullopt;

    const double p = smoothStep(elapsedSinceCut / handoffDur);
    auto lerpToCurrent = [p](double a, double b) { return a + (b - a) * p; };
    const auto &from = outgoing.finalRect;
    const auto &to = currentScreen.finalRect;
    const auto &rest = currentScreen.baseRect;
    CompositionRect rect{lerpToCurrent(from.x, to.x), lerpToCurrent(from.y, to.y),
                         std::max(1.0, lerpToCurrent(from.width, to.width)),
                         std::max(1.0, lerpToCurrent(from.height, to.height))};
    const double restW = std::max(rest.width, 1.0);
    const double restH = std::max(rest.height, 1.0);

    RecordingHandoffResult res;
    res.applied = true;
    res.handoffProgress = p;
    res.handoffDuration = handoffDur;
    res.finalRect = rect;
    res.finalCornerRadius = lerpToCurrent(outgoing.finalCornerRadius, currentScreen.finalCornerRadius);
    res.finalBorderWidth = lerpToCurrent(outgoing.finalBorderWidth, currentScreen.finalBorderWidth);
    res.viewport.scale = std::min(rect.width / restW, rect.height / restH);
    res.viewport.translation = {
        (rect.x + rect.width * 0.5 - (rest.x + rest.width * 0.5)) / restW,
        (rect.y + rect.height * 0.5 - (rest.y + rest.height * 0.5)) / restH};
    return res;
}

} // namespace dogsc
