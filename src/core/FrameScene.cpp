#include "FrameScene.h"
#include "RecordingHandoff.h"
#include <algorithm>
#include <cmath>
#include <numbers>
namespace dogsc {
namespace {
double safe(double value, double fallback, double lo, double hi) {
    return std::clamp(std::isfinite(value) ? value : fallback, lo, hi);
}
std::optional<FrameCursorScene> cursorScene(const std::optional<PointerSample> &sample,
                                            const RecorderProject &p,
                                            std::optional<CursorAssetMetrics> metrics,
                                            const QHash<QString, CursorAssetMetrics> &byId,
                                            const FrameScreenScene &screen, QSizeF canvas) {
    if (!sample || !p.cursorStyle.effectivelyVisible())
        return std::nullopt;
    const auto asset =
        p.cursorStyle.assetId == "system.automatic"
            ? (sample->recordedCursorAssetId.isEmpty() ? QString("system.arrow")
                                                       : sample->recordedCursorAssetId)
            : p.cursorStyle.assetId;
    if (const auto it = byId.constFind(asset); it != byId.cend())
        metrics = it.value();
    if (!metrics)
        return std::nullopt;
    const CompositionPoint local = screen.contentPointForSource({sample->location.x(), sample->location.y()});
    if (!(local.x >= 0 && local.x <= 1 && local.y >= 0 && local.y <= 1))
        return std::nullopt;
    const CompositionPoint point{screen.finalRect.x + local.x * screen.finalRect.width,
                                 screen.finalRect.y + local.y * screen.finalRect.height};
    double pressScale = 1.0;
    if (p.cursorStyle.pressesOnClick && sample->isClicking) {
        const double phase = sample->clickPhase ? sample->clickPhase->progress : 0.15;
        if (phase >= 0.0 && phase < 0.45) {
            const double press = std::sin(std::clamp(phase / 0.45, 0.0, 1.0) * std::numbers::pi);
            pressScale = 1.0 - 0.14 * press;
        }
    }
    const auto layout = cursorLayout(point, std::min(canvas.width(), canvas.height()),
                                     p.cursorStyle.size * pressScale, *metrics);
    if (!layout)
        return std::nullopt;
    const FrameShadow shadow{HexColor{HexColor::black},
                             .42,
                             std::max(layout->clickEffectHeight * 1.5 / 44, .5),
                             {0, std::max(layout->clickEffectHeight / 44, .5)}};
    return FrameCursorScene{asset,
                            *metrics,
                            local,
                            *layout,
                            sample->isClicking,
                            sample->clickPhase,
                            p.cursorStyle.clickEffectStyle,
                            p.cursorStyle.clickColor,
                            std::clamp(p.cursorStyle.clickOpacity, .05, 1.0),
                            std::clamp(p.cursorStyle.clickScale, .4, 3.0),
                            std::isfinite(sample->rotationRadians) ? sample->rotationRadians : 0,
                            shadow,
                            FrameCursorAttachment::screen,
                            pressScale};
}
FrameStickerScene stickerScene(const StickerTransitionSample &s) {
    const auto &c = s.clip;
    const double visibility = s.visibility;
    const auto transform = stickerAnimationTransform(s.preset, s.progress, c.position, c.width);
    return {c.id,
            c.relativePath,
            c.position,
            std::clamp(c.width, .02, 2.0),
            c.rotationDegrees * std::numbers::pi / 180,
            std::clamp(c.opacity, 0.0, 1.0) * visibility,
            transform.scale,
            transform.offset,
            std::max(c.cornerRadius, 0.0),
            std::max(c.borderWidth, 0.0),
            c.borderColor,
            std::clamp(c.shadowOpacity, 0.0, 1.0),
            std::max(c.shadowRadius, 0.0),
            {c.shadowOffsetX, c.shadowOffsetY},
            std::max(c.backdropBlur, 0.0) * visibility,
            c.backdropBlurIncludesCamera,
            c.hidesScreen,
            c.hidesCamera,
            visibility,
            c.layerIndex,
            c.aboveCamera};
}
} // namespace
FrameScene evaluateFrameScene(const RecorderProject &rawProject, const FrameSceneRequest &r) {
    const double width = std::max(r.canvasSize.width(), 2.0),
                 height = std::max(r.canvasSize.height(), 2.0),
                 time = std::isfinite(r.time) ? std::max(r.time, 0.0) : 0;
    const auto resolvedScene = rawProject.resolvedSceneAt(time, r.outputDuration.value_or(0.0));
    const RecorderProject &p = resolvedScene.project;
    const auto zoom = r.zoomTrack ? r.zoomTrack->bounded(r.outputDuration)
                                  : ZoomTrack(p.timeline.zoomClips, r.outputDuration);
    std::optional<ScreenMotionTrack> localScreen;
    const auto *screenTrack = r.screenMotionTrack;
    if (!screenTrack) {
        localScreen.emplace(p.timeline.screenMotionClips);
        screenTrack = &*localScreen;
    }
    const auto activeZoom = zoom.activeClip(time);
    const auto activeAutomatic =
        activeZoom && activeZoom->origin == ZoomOrigin::automatic ? activeZoom : std::nullopt;
    const auto hardCutAutomatic =
        (activeAutomatic && activeAutomatic->enterDuration <= 0.001 &&
         !zoom.adjacentPrevious(*activeAutomatic))
            ? activeAutomatic
            : std::nullopt;
    const bool reanchor = activeAutomatic && r.pointerTrack &&
                          r.pointerTrack->automaticEntryStartsAfterCut(*activeAutomatic);
    const bool suppressesBridgeForHardCut =
        hardCutAutomatic && r.pointerTrack &&
        r.pointerTrack->automaticEntryStartsAfterCut(*hardCutAutomatic);
    auto pointer = (!suppressesBridgeForHardCut && r.pointerEvaluation)
                       ? *r.pointerEvaluation
                       : (r.pointerTrack ? r.pointerTrack->evaluation(time, p.motion, p.cursorStyle,
                                                                      hardCutAutomatic)
                                         : PointerTrackEvaluation{});
    std::optional<CompositionPoint> automaticFocus, inheritedFocus;
    if (activeAutomatic)
        automaticFocus =
            r.pointerTrack ? r.pointerTrack->automaticCameraFocus(time, *activeAutomatic, p.motion)
                           : activeAutomatic->focus;
    if (activeZoom)
        if (auto previous = zoom.adjacentPrevious(*activeZoom))
            if (previous->origin == ZoomOrigin::automatic)
                inheritedFocus = r.pointerTrack ? r.pointerTrack->automaticCameraFocus(
                                                      previous->endTime, *previous, p.motion)
                                                : previous->focus;
    std::optional<CompositionPoint> screenAutomaticFocus, screenInheritedFocus;
    if (const auto activeScreen = screenTrack->activeClip(time)) {
        if (activeScreen->origin == ZoomOrigin::automatic) {
            const auto proxy = activeScreen->automaticFocusProxyClip();
            screenAutomaticFocus =
                r.pointerTrack ? r.pointerTrack->automaticCameraFocus(time, proxy, p.motion)
                               : activeScreen->target.position;
        }
        if (const auto prevScreen = screenTrack->adjacentPrevious(*activeScreen)) {
            if (prevScreen->origin == ZoomOrigin::automatic) {
                const auto prevProxy = prevScreen->automaticFocusProxyClip();
                screenInheritedFocus =
                    r.pointerTrack
                        ? r.pointerTrack->automaticCameraFocus(prevScreen->timing.endTime(),
                                                               prevProxy, p.motion)
                        : prevScreen->target.position;
            }
        }
    }
    std::optional<MediaRotation> activeMediaRotation;
    if (rawProject.timeline.sourceSequence.segments) {
        double cursorOut = 0.0;
        const auto &segs = *rawProject.timeline.sourceSequence.segments;
        for (qsizetype i = 0; i < segs.size(); ++i) {
            const double segDur = segs[i].sourceDuration / std::max(segs[i].playbackRate, 1e-4);
            if (time < cursorOut + segDur || i + 1 == segs.size()) {
                if (segs[i].mediaRotation && !segs[i].mediaRotation->isIdentity())
                    activeMediaRotation = segs[i].mediaRotation;
                break;
            }
            cursorOut += segDur;
        }
    }
    const auto clampedCrop = p.canvas.crop.clamped();
    const double cropRatio = clampedCrop.width / std::max(clampedCrop.height, 1e-6);
    const double croppedSourceAspect = std::max(r.sourceAspectRatio, 1e-4) * cropRatio;
    std::optional<MediaRotation::Transform> mediaTransform;
    if (activeMediaRotation)
        mediaTransform = MediaRotation::Transform(*activeMediaRotation, croppedSourceAspect);
    const double effectiveSourceAspect =
        (mediaTransform && mediaTransform->swapsAxes)
            ? (1.0 / std::max(r.sourceAspectRatio * cropRatio * cropRatio, 1e-6))
            : r.sourceAspectRatio;
    std::optional<double> cameraAspect;
    if (r.cameraSourceSize)
        cameraAspect = std::max(r.cameraSourceSize->width(), 1.0) /
                       std::max(r.cameraSourceSize->height(), 1.0);
    const double styleScale = canonicalStyleScale(width, height);
    const auto geometry = evaluateComposition(
        p, time, width, height, effectiveSourceAspect, cameraAspect, styleScale, automaticFocus,
        inheritedFocus, reanchor, &zoom, screenTrack, r.cameraMotionTrack, screenAutomaticFocus,
        screenInheritedFocus);
    const bool hasSticker = std::any_of(
        p.timeline.stickerClips.cbegin(), p.timeline.stickerClips.cend(),
        [](const auto &c) { return c.timing.startTime <= .0001 && c.timing.endTime() > .0001; });
    const bool hasCamera =
        ((p.media && p.media->camera) || r.cameraSourceSize) && !p.camera.isHidden;
    const auto roster = p.openingSequence.participatingElements(hasCamera, hasSticker);

    const auto opening = openingSample(OpeningSequenceElement::screen, p.openingSequence, roster,
                                       time, width, height);
    auto screenGeometry = geometry.screen;
    if (const auto handoff = evaluateCrossSourceZoomHandoff(
            rawProject, time, screenGeometry, width, height, r.sourceAspectRatio, cameraAspect,
            styleScale, zoom, *screenTrack, r.cameraMotionTrack, r.outputDuration.value_or(0.0));
        handoff && handoff->applied) {
        screenGeometry.finalRect = handoff->finalRect;
        screenGeometry.viewport = handoff->viewport;
        screenGeometry.finalCornerRadius = handoff->finalCornerRadius;
        screenGeometry.finalBorderWidth = handoff->finalBorderWidth;
    }
    screenGeometry.finalRect = openingRect(screenGeometry.finalRect, opening);
    screenGeometry.finalCornerRadius *= opening.scale;
    screenGeometry.finalBorderWidth *= opening.scale;
    screenGeometry.rotationX += opening.rotationX;
    screenGeometry.rotationY += opening.rotationY;
    screenGeometry.perspective =
        std::clamp(screenGeometry.perspective + opening.perspective, 0.0, 2.0);
    std::optional<FrameShadow> shadow;
    if (p.canvas.shadowStrength > 0) {
        const double scale =
            styleScale * screenGeometry.manualScale * screenGeometry.viewport.scale * opening.scale;
        shadow = FrameShadow{HexColor{HexColor::black},
                             std::clamp(p.canvas.shadowStrength, 0.0, 1.0),
                             std::max(22 * scale, 0.0),
                             {0, 12 * scale}};
    }
    const auto decoration =
        evaluateScreenDecoration(p.canvas, screenGeometry, styleScale, opening.scale);
    const auto projectionRect = decoration ? decoration->outerRect : screenGeometry.finalRect;
    const CompositionPoint anchor{
        screenGeometry.finalRect.x +
            screenGeometry.finalRect.width * screenGeometry.projectionAnchor.x,
        screenGeometry.finalRect.y +
            screenGeometry.finalRect.height * screenGeometry.projectionAnchor.y};
    const auto quad =
        projectScreen(projectionRect, screenGeometry.rotationX, screenGeometry.rotationY,
                      screenGeometry.rotationZ, screenGeometry.perspective, anchor);
    QVector<FrameMosaicScene> mosaics;
    auto appendMosaic = [&](const MosaicClip &c) {
        mosaics.push_back(
            {c.sourceRect.clamped(), safe(c.cornerRadius, 0, 0, .5), c.style,
             safe(c.intensity, .5, 0, 1), safe(c.spotlightDimming, .22, 0, .75),
             safe(overlayEffectProgress(c.timing, c.transitionStyle, c.transitionInDuration,
                                        c.transitionOutDuration, time),
                  1, 0, 1)});
    };
    if (r.mosaicTrack) {
        r.mosaicTrack->visitActive(time, appendMosaic);
    } else {
        for (const auto &c : p.timeline.mosaicClips)
            if (c.timing.contains(time))
                appendMosaic(c);
    }
    std::optional<CompositionPoint> pointerPosition;
    if (pointer.position)
        pointerPosition = CompositionPoint{pointer.position->x(), pointer.position->y()};
    const auto activeScreenClip = screenTrack->activeClip(time);
    double shotWeight = std::clamp(geometry.screen.zoom.framingProgress, 0.0, 1.0);
    if (activeScreenClip) {
        const double elapsed = std::max(time - activeScreenClip->timing.startTime, 0.0);
        const double enterDur = std::max(activeScreenClip->timing.leadInDuration, 1e-4);
        const double screenWeight = std::clamp(elapsed / enterDur, 0.0, 1.0);
        shotWeight = std::max(shotWeight, screenWeight);
    }
    std::optional<RecordingLens> shotOverride;
    uint32_t shotOverrideComponents = LensComponents::none;
    if (activeScreenClip && activeScreenClip->lens &&
        activeScreenClip->lensComponents != LensComponents::none) {
        shotOverride = activeScreenClip->lens;
        shotOverrideComponents = activeScreenClip->lensComponents;
    } else if (activeZoom && activeZoom->lens &&
               activeZoom->lensComponents != LensComponents::none) {
        shotOverride = activeZoom->lens;
        shotOverrideComponents = activeZoom->lensComponents;
    }
    const ScreenLook screenLook = evaluateScreenLook(
        p.canvas.lens, shotWeight, shotOverride, shotOverrideComponents,
        p.timeline.screenEffectClips, time, r.outputDuration.value_or(0.0));
    ScreenExposure screenExposure;
    double motionBlurStrength = 0.0;
    if (evaluateMotionBlurEnabled(p.canvas.lens, shotWeight, shotOverride,
                                  shotOverrideComponents, motionBlurStrength)) {
        constexpr double dt = 1.0 / 120.0;
        const double tPrev = std::max(time - dt, 0.0);
        const double tNext = time + dt;
        const auto gPrev = evaluateComposition(
            p, tPrev, width, height, r.sourceAspectRatio, cameraAspect, styleScale, automaticFocus,
            inheritedFocus, reanchor, &zoom, screenTrack, r.cameraMotionTrack, screenAutomaticFocus,
            screenInheritedFocus);
        const auto gNext = evaluateComposition(
            p, tNext, width, height, r.sourceAspectRatio, cameraAspect, styleScale, automaticFocus,
            inheritedFocus, reanchor, &zoom, screenTrack, r.cameraMotionTrack, screenAutomaticFocus,
            screenInheritedFocus);
        const double span = std::max(tNext - tPrev, 1e-4);
        const double shutter = (1.0 / 60.0) * motionBlurStrength;
        const double dx = (gNext.screen.finalRect.midX() - gPrev.screen.finalRect.midX()) / span * shutter;
        const double dy = (gNext.screen.finalRect.midY() - gPrev.screen.finalRect.midY()) / span * shutter;
        const double dw = (gNext.screen.finalRect.width - gPrev.screen.finalRect.width) / span * shutter;
        const double dh = (gNext.screen.finalRect.height - gPrev.screen.finalRect.height) / span * shutter;
        screenExposure.constant = {dx, dy};
        screenExposure.linearX = {dw * 0.5, 0.0};
        screenExposure.linearY = {0.0, dh * 0.5};
        screenExposure.strength = motionBlurStrength;
    }
    const bool isCameraOnly = p.capture.source == CaptureSource::cameraOnly;
    CompositionPoint opticsFocus{0.5, 0.5};
    if (p.canvas.lens.tracksCursor && pointerPosition) {
        const auto crop = p.canvas.crop.clamped();
        opticsFocus = {std::clamp((pointerPosition->x - crop.x) / std::max(crop.width, 1e-4), 0.0, 1.0),
                       std::clamp((pointerPosition->y - crop.y) / std::max(crop.height, 1e-4), 0.0, 1.0)};
    } else if (activeZoom) {
        opticsFocus = geometry.screen.zoom.focus;
    }
    const double opticsMag =
        std::max(geometry.screen.viewport.scale * screenGeometry.manualScale, 1.0);
    FrameScreenScene screen{p.canvas.crop.clamped(),
                            mediaTransform,
                            screenGeometry.fittedRect,
                            screenGeometry.baseRect,
                            screenGeometry.finalRect,
                            quad,
                            std::max(screenGeometry.finalCornerRadius, 0.0),
                            std::max(screenGeometry.finalBorderWidth, 0.0),
                            p.canvas.borderColor,
                            std::clamp(p.canvas.insetOpacity, 0.0, 1.0),
                            shadow,
                            decoration,
                            mosaics,
                            evaluateFocusScene(activeZoom, activeScreenClip,
                                               geometry.screen.zoom.focus, p.canvas.crop,
                                               pointerPosition, time, p.motion),
                            std::clamp(opening.opacity, 0.0, 1.0),
                            isCameraOnly ? p.camera.beauty.clamped() : CameraBeautySettings{},
                            screenLook,
                            screenExposure,
                            isCameraOnly ? PictureColor{} : p.canvas.pictureColor.clamped(),
                            opticsFocus,
                            opticsMag};
    std::optional<FrameCameraScene> camera;
    if (geometry.camera) {
        const auto &evaluation = *geometry.camera;
        const auto cameraOpening = openingSample(OpeningSequenceElement::camera, p.openingSequence,
                                                 roster, time, width, height);
        const auto rect = openingRect(evaluation.rect, cameraOpening);
        std::optional<CameraContentFillLayout> fill;
        if (r.cameraSourceSize)
            fill = cameraContentFill(
                r.cameraSourceSize->width(), r.cameraSourceSize->height(), rect,
                {p.camera.isMirrored ? 1 - p.camera.contentPosition.x : p.camera.contentPosition.x,
                 p.camera.contentPosition.y},
                p.camera.contentScale);
        std::optional<FrameShadow> cameraShadow;
        if (p.camera.shadowStrength > 0)
            cameraShadow = FrameShadow{HexColor{HexColor::black},
                                       std::clamp(p.camera.shadowStrength, 0.0, 1.0),
                                       std::max(14 * styleScale, 0.0),
                                       {0, 8 * styleScale}};
        camera = FrameCameraScene{
            rect,
            fill,
            std::max(evaluation.cornerRadius * cameraOpening.scale, 0.0),
            std::max(evaluation.borderWidth * cameraOpening.scale, 0.0),
            HexColor{HexColor::white},
            cameraShadow,
            p.camera.isHidden ? 0
                              : std::clamp(evaluation.opacity * cameraOpening.opacity, 0.0, 1.0),
            p.camera.isMirrored,
            p.camera.beauty.clamped(),
            isCameraOnly ? p.canvas.pictureColor.clamped() : PictureColor{}};
    }
    const QSizeF canvas(width, height);
    const auto cursor =
        cursorScene(pointer.cursor, p, r.cursorMetrics, r.cursorMetricsByAssetId, screen, canvas);
    std::optional<StickerTransitionTrack> localSticker;
    const auto *stickerTrack = r.stickerTrack;
    if (!stickerTrack) {
        localSticker.emplace(p.timeline.stickerClips);
        stickerTrack = &*localSticker;
    }
    const auto stickerSample = stickerTrack->sample(
        time, p.openingSequence.isEnabled &&
                  p.openingSequence.includedElements.contains(OpeningSequenceElement::stickers));
    const auto stickerOpening = openingSample(OpeningSequenceElement::stickers, p.openingSequence,
                                              roster, time, width, height);
    QVector<FrameStickerScene> stickers;
    for (const auto &sample : stickerSample.stickers) {
        auto s = stickerScene(sample);
        s.offset.x += stickerOpening.offset.x / width;
        s.offset.y += stickerOpening.offset.y / height;
        s.scale *= stickerOpening.scale;
        s.opacity *= stickerOpening.opacity;
        stickers.push_back(s);
    }
    QVector<FrameVideoOverlayScene> videoOverlays;
    auto appendVideoOverlay = [&](const VideoClip &vc) {
        const double elapsed = std::max(time - vc.timing.startTime, 0.0);
        const double srcTime = vc.isFreezeFrame
                                   ? std::max(vc.sourceStart, 0.0)
                                   : std::max(vc.sourceStart + elapsed * vc.playbackRate, 0.0);
        videoOverlays.push_back({vc.id,
                                 vc.sourcePath,
                                 srcTime,
                                 vc.position,
                                 std::clamp(vc.width, .05, 1.5),
                                 vc.rotationDegrees * std::numbers::pi / 180,
                                 std::clamp(vc.opacity, 0.0, 1.0),
                                 std::max(vc.cornerRadius, 0.0),
                                 vc.mediaRotation,
                                 vc.layerIndex,
                                 vc.aboveCamera});
    };
    if (r.videoOverlayTrack) {
        r.videoOverlayTrack->visitActive(time, appendVideoOverlay);
    } else {
        for (const auto &vc : p.timeline.videoClips)
            if (vc.timing.contains(time))
                appendVideoOverlay(vc);
    }
    std::stable_sort(videoOverlays.begin(), videoOverlays.end(),
                     [](const auto &a, const auto &b) {
                         return a.layerIndex == b.layerIndex ? a.id < b.id
                                                             : a.layerIndex < b.layerIndex;
                     });
    QVector<FrameAnimationScene> animations;
    auto appendAnimation = [&](const AnimationClip &ac) {
        const double elapsed = std::max(time - ac.timing.startTime, 0.0);
        const double remaining = std::max(ac.timing.endTime() - time, 0.0);
        const double enterDur = std::min(std::max(ac.enterDuration, 0.0), ac.timing.duration * 0.5);
        const double exitDur = std::min(std::max(ac.exitDuration, 0.0), ac.timing.duration * 0.5);
        const double enterT = enterDur > 1e-4 ? smoothstepTransition(elapsed, enterDur) : 1.0;
        const double exitT =
            (exitDur > 1e-4 && remaining < exitDur) ? smoothstepTransition(remaining, exitDur) : 1.0;
        const double localTime = ac.timeOffset + elapsed * std::max(ac.playbackRate, 0.1);
        animations.push_back(FrameAnimationScene{
            ac.id,
            ac.templateKind,
            ac.title,
            ac.subtitle,
            ac.badgeText,
            ac.htmlSource,
            ac.position,
            std::clamp(ac.width, .12, 1.2),
            ac.rotationDegrees * std::numbers::pi / 180.0,
            std::clamp(ac.opacity, 0.0, 1.0) * enterT * exitT,
            ac.accentColor,
            ac.backgroundColor,
            ac.textColor,
            std::clamp(ac.backgroundOpacity, 0.0, 1.0),
            enterT,
            exitT,
            localTime,
            ac.timing.duration,
            ac.layerIndex,
            ac.aboveCamera});
    };
    if (r.animationTrack) {
        r.animationTrack->visitActive(time, appendAnimation);
    } else {
        for (const auto &ac : p.timeline.animationClips)
            if (ac.timing.contains(time))
                appendAnimation(ac);
    }
    std::stable_sort(animations.begin(), animations.end(), [](const auto &a, const auto &b) {
        return a.layerIndex == b.layerIndex ? a.id < b.id : a.layerIndex < b.layerIndex;
    });
    QVector<FrameSubtitleScene> subtitles;
    if (!p.timeline.subtitleCues.isEmpty()) {
        const SubtitleStyle style = p.timeline.subtitleStyle.value_or(SubtitleStyle{});
        auto appendSubtitle = [&](const SubtitleCue &cue) {
            const QString trimmed = cue.text.trimmed();
            if (trimmed.isEmpty())
                return;
            const double enterDur = std::min(0.18, cue.timing.duration * 0.35);
            const double elapsed = std::max(time - cue.timing.startTime, 0.0);
            const double enterT =
                enterDur > 1e-4 ? smoothstepTransition(elapsed, enterDur) : 1.0;
            const double exitRem = std::max(cue.timing.endTime() - time, 0.0);
            const double exitDur = enterDur * 0.8;
            const double exitT =
                (style.entrance != SubtitleEntrance::none && exitDur > 1e-4 && exitRem < exitDur)
                    ? smoothstepTransition(exitRem, exitDur)
                    : 1.0;
            double opacity = 1.0;
            double offsetY = 0.0;
            double scale = 1.0;
            double progress = 1.0;
            switch (style.entrance) {
            case SubtitleEntrance::none:
                break;
            case SubtitleEntrance::fade:
                opacity = enterT * exitT;
                break;
            case SubtitleEntrance::rise:
                opacity = enterT * exitT;
                offsetY = (1.0 - enterT) * height * 0.018;
                break;
            case SubtitleEntrance::pop:
                opacity = enterT * exitT;
                scale = 0.90 + 0.10 * enterT;
                break;
            case SubtitleEntrance::typewriter:
                opacity = exitT;
                progress =
                    std::clamp(elapsed / std::max(cue.timing.duration * 0.65, 0.25), 0.0, 1.0);
                break;
            }
            subtitles.push_back(FrameSubtitleScene{
                cue.id, trimmed,
                style.showsSecondary ? cue.secondaryText : std::nullopt, style,
                std::clamp(opacity, 0.0, 1.0), offsetY, scale, progress});
        };
        if (r.subtitleTrack) {
            r.subtitleTrack->visitActive(time, appendSubtitle);
        } else {
            for (const auto &cue : p.timeline.subtitleCues)
                if (cue.timing.contains(time))
                    appendSubtitle(cue);
        }
    }
    QVector<FrameLayerRole> order{FrameLayerRole::background, FrameLayerRole::screen};
    if (cursor)
        order.push_back(FrameLayerRole::cursor);
    if (screen.focusEffect || std::any_of(mosaics.cbegin(), mosaics.cend(), [](const auto &m) {
            return m.style == MosaicEffectStyle::spotlight;
        }))
        order.push_back(FrameLayerRole::spotlight);
    if (camera && camera->opacity > 0)
        order.push_back(FrameLayerRole::camera);
    if (!stickers.isEmpty() || !videoOverlays.isEmpty() || !animations.isEmpty())
        order.push_back(FrameLayerRole::stickers);
    if (!subtitles.isEmpty())
        order.push_back(FrameLayerRole::subtitles);
    std::optional<FrameKeyboardHintScene> keyboardHint;
    if (r.pointerTrack) {
        keyboardHint = evaluateKeyboardHint(r.pointerTrack->keyboardMarkers(),
                                            p.timeline.keyboardHintEdits, p.canvas.keyboardHints,
                                            time);
    }
    return {time,
            canvas,
            r.color,
            {p.canvas.backgroundSource, std::max(p.canvas.backgroundBlur * styleScale, 0.0),
             std::max(p.canvas.patternScale, .1), std::clamp(p.canvas.patternOpacity, 0.0, 1.0)},
            screen,
            camera,
            cursor,
            stickers,
            stickerSample.backdrop,
            order,
            videoOverlays,
            subtitles,
            resolvedScene.transitionFadeBlack,
            animations,
            keyboardHint};
}
FrameRenderPlan evaluateFrameRenderPlan(const RecorderProject &p, FrameSceneRequest r,
                                        double duration, int fps,
                                        const TimelineMediaPlan *cameraTimeline) {
    const double safeDuration = std::isfinite(duration) ? std::max(duration, 0.0) : 0,
                 time = std::isfinite(r.time) ? std::clamp(r.time, 0.0, safeDuration) : 0;
    r.time = time;
    r.outputDuration = safeDuration;
    if (cameraTimeline && !cameraTimeline->slice(time))
        r.cameraSourceSize.reset();
    return {time, safeDuration, std::max(fps, 1), evaluateFrameScene(p, r)};
}
FrameRenderPlan refreshingFrameCursor(const FrameRenderPlan &plan, double time,
                                      const RecorderProject &p, const ProjectPointerTrack *track,
                                      std::optional<CursorAssetMetrics> metrics,
                                      const QHash<QString, CursorAssetMetrics> &byId,
                                      const ZoomTrack &zoom) {
    const double safeTime = std::isfinite(time) ? std::clamp(time, 0.0, plan.outputDuration) : 0;
    auto active = zoom.activeClip(safeTime);
    if (active && active->origin != ZoomOrigin::automatic)
        active.reset();
    const auto pointer = track ? track->evaluation(safeTime, p.motion, p.cursorStyle, active)
                               : PointerTrackEvaluation{};
    auto result = plan;
    result.presentationTime = safeTime;
    // Keep video and animated wallpaper phase while the cursor follows display time.
    result.scene.cursor =
        cursorScene(pointer.cursor, p, metrics, byId, plan.scene.screen, plan.scene.canvasSize);
    auto &order = result.scene.layerOrder;
    order.removeAll(FrameLayerRole::cursor);
    if (result.scene.cursor) {
        const auto i = order.indexOf(FrameLayerRole::screen);
        if (i >= 0)
            order.insert(i + 1, FrameLayerRole::cursor);
    }
    return result;
}
} // namespace dogsc
