#include "CompositionScene.h"
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
double mix(double a, double b, double t) {
    return a + (b - a) * t;
}
template <class Clip, class Track> class MotionTrackCache {
    struct Entry {
        QVector<Clip> key;
        Track track;
    };
    QMutex m_mutex;
    QVector<Entry> m_entries;

  public:
    Track value(const QVector<Clip> &clips) {
        QMutexLocker guard(&m_mutex);
        for (const auto &entry : m_entries)
            if (entry.key == clips)
                return entry.track;
        Track track(clips);
        m_entries.prepend({clips, track});
        if (m_entries.size() > 4)
            m_entries.removeLast();
        return track;
    }
};
MotionTrackCache<ScreenMotionClip, ScreenMotionTrack> screenCache;
MotionTrackCache<CameraMotionClip, CameraMotionTrack> cameraCache;
} // namespace
ScreenDecorationInsets decorationInsetsAtScaleOne(ScreenFrameStyle style, double frameScale,
                                                  double toolbarScale, double w, double h,
                                                  double scale) {
    if (style == ScreenFrameStyle::none)
        return {};
    const double safeScale = std::max(scale, .0001), frame = std::clamp(frameScale, .6, 1.6),
                 toolbar = std::clamp(toolbarScale, .65, 1.6), visual = safeScale * frame;
    switch (style) {
    case ScreenFrameStyle::none:
        return {};
    case ScreenFrameStyle::windowLight:
    case ScreenFrameStyle::windowDark:
    case ScreenFrameStyle::browserLight:
    case ScreenFrameStyle::browserDark:
        return {std::min(std::max(46 * visual * toolbar, 4 * safeScale),
                         std::max(std::max(h, 0.0) * .25, 4 * safeScale)),
                0, 0, 0};
    default: {
        const bool tablet = style == ScreenFrameStyle::deviceTablet ||
                            style == ScreenFrameStyle::deviceTabletPortrait ||
                            style == ScreenFrameStyle::deviceTabletLandscape;
        const double edge = std::max(std::min(w, h), 1.0),
                     bezel =
                         std::min(std::max(edge * (tablet ? .035 : .026) * frame, 2 * safeScale),
                                  edge * (tablet ? .08 : .07));
        return {bezel, bezel, bezel, bezel};
    }
    }
}
double canonicalStyleScale(double width, double height) {
    return std::max(std::min(width, height), 1.0) / 1080;
}
ProjectedScreenQuad ScreenSceneEvaluation::projectedQuad() const {
    return projectScreen(finalRect, rotationX, rotationY, rotationZ, perspective,
                         CompositionPoint{finalRect.x + finalRect.width * projectionAnchor.x,
                                          finalRect.y + finalRect.height * projectionAnchor.y});
}
CameraSceneEvaluation evaluateCamera(const CameraStyle &style, const CameraMotionSample &sample,
                                     double zoom, double canvasWidth, double canvasHeight,
                                     double styleScale) {
    const double w = std::max(canvasWidth, 2.0), h = std::max(canvasHeight, 2.0),
                 base = std::min(w, h), progress = std::clamp((zoom - 1) / .565, 0.0, 1.0),
                 zoomScale = 1 + (style.scaleDuringZoom - 1) * progress,
                 preferredH = std::min(
                     std::max(base * sample.size * zoomScale, 72 * std::max(styleScale, .0001)),
                     base * 1.2),
                 preferredW = preferredH * std::max(sample.aspectRatio, .01),
                 fit = std::min({1.0, w * 1.2 / std::max(preferredW, .0001),
                                 h * 1.2 / std::max(preferredH, .0001)}),
                 cameraW = preferredW * fit, cameraH = preferredH * fit;
    const auto position = constrainedPoint(sample.position, 0);
    const CompositionRect shaped{position.x * (w - cameraW), position.y * (h - cameraH), cameraW,
                                 cameraH};
    const double fullscreen = std::clamp(sample.fullscreenProgress, 0.0, 1.0);
    const CompositionRect rect{mix(shaped.x, 0, fullscreen), mix(shaped.y, 0, fullscreen),
                               mix(shaped.width, w, fullscreen), mix(shaped.height, h, fullscreen)};
    return {rect,
            std::min(rect.width, rect.height) * std::clamp(sample.cornerFraction, 0.0, .5),
            std::clamp(style.borderWidth, 0.0, 18.0) * std::max(styleScale, .0001) *
                (1 - fullscreen),
            zoomScale,
            std::clamp(sample.opacity, 0.0, 1.0),
            fullscreen};
}
CompositionSceneEvaluation
evaluateComposition(const RecorderProject &p, double time, double canvasWidth, double canvasHeight,
                    double sourceAspect, std::optional<double> cameraAspect, double styleScale,
                    std::optional<CompositionPoint> automaticFocus,
                    std::optional<CompositionPoint> inheritedFocus, bool reanchor,
                    const ZoomTrack *zoomTrack, const ScreenMotionTrack *screenTrack,
                    const CameraMotionTrack *cameraTrack,
                    std::optional<CompositionPoint> screenAutomaticFocus,
                    std::optional<CompositionPoint> screenInheritedFocus) {
    const double w = std::max(canvasWidth, 2.0), h = std::max(canvasHeight, 2.0),
                 scale = std::max(styleScale, .0001);
    const auto crop = p.canvas.crop.clamped();
    const double aspect = std::max(sourceAspect * crop.width / crop.height, .01),
                 maximumPadding = std::min(w, h) * .42,
                 padding = std::clamp(p.canvas.padding * scale, 0.0, maximumPadding),
                 availableW = std::max(w - padding * 2, 2.0),
                 availableH = std::max(h - padding * 2, 2.0);
    double fitW = availableW, fitH = availableW / aspect;
    if (availableW / std::max(availableH, 1.0) > aspect) {
        fitW = availableH * aspect;
        fitH = availableH;
    }
    const CompositionRect fitted{(w - fitW) / 2, (h - fitH) / 2, fitW, fitH};
    const double sampleTime = std::isfinite(time) ? std::max(time, 0.0) : 0;
    ScreenMotionState base;
    base.position = p.canvas.contentPosition;
    base.scale = p.canvas.contentScale;
    const double border = std::clamp(p.canvas.borderWidth, 0.0, 60.0) * scale;
    const auto insets =
        decorationInsetsAtScaleOne(p.canvas.screenFrame, p.canvas.screenFrameScale,
                                   p.canvas.screenFrameToolbarScale, fitW, fitH, scale);
    std::optional<ScreenMotionTrack> localScreen;
    if (!screenTrack) {
        localScreen = screenCache.value(p.timeline.screenMotionClips);
        screenTrack = &*localScreen;
    }
    const auto motion = screenTrack->sampleLayout(
        sampleTime, base, p.motion,
        ScreenAnchorViewport{w, h, fitW, fitH, border, insets.top, insets.right, insets.bottom,
                             insets.left},
        screenAutomaticFocus, screenInheritedFocus);
    const double manualScale = std::clamp(motion.state.scale, .2, 4.0),
                 px = std::isfinite(motion.state.position.x) ? motion.state.position.x : .5,
                 py = std::isfinite(motion.state.position.y) ? motion.state.position.y : .5,
                 scaledW = fitW * manualScale, scaledH = fitH * manualScale,
                 baseBorder = border * manualScale,
                 offsetX = motion.manualOffset ? motion.manualOffset->x
                                               : (px - .5) * (w - scaledW - baseBorder * 2),
                 offsetY = motion.manualOffset ? motion.manualOffset->y
                                               : (py - .5) * (h - scaledH - baseBorder * 2);
    const CompositionRect baseRect{fitted.midX() - scaledW / 2 + offsetX,
                                   fitted.midY() - scaledH / 2 + offsetY, scaledW, scaledH};
    std::optional<ZoomTrack> localZoom;
    if (!zoomTrack) {
        localZoom.emplace(p.timeline.zoomClips);
        zoomTrack = &*localZoom;
    }
    const auto zoom =
        zoomTrack->sample(sampleTime, p.motion, automaticFocus, inheritedFocus, reanchor);
    const double tolerance = std::max(w, h) * .000000001;
    const bool covers = p.canvas.screenFrame == ScreenFrameStyle::none &&
                        !screenTrack->activeClip(sampleTime) && baseRect.x <= tolerance &&
                        baseRect.y <= tolerance && baseRect.x + baseRect.width >= w - tolerance &&
                        baseRect.y + baseRect.height >= h - tolerance;
    std::optional<CompositionRect> visible;
    if (covers)
        visible = CompositionRect{-baseRect.x / baseRect.width, -baseRect.y / baseRect.height,
                                  w / baseRect.width, h / baseRect.height};
    const auto viewport = ZoomViewportTransform::make(zoom, crop, visible);
    const double decorationGrowth = manualScale * (viewport.scale - 1) / 2;
    const CompositionRect finalRect{baseRect.midX() - baseRect.width * viewport.scale / 2 +
                                        viewport.translation.x * baseRect.width +
                                        (insets.left - insets.right) * decorationGrowth,
                                    baseRect.midY() - baseRect.height * viewport.scale / 2 +
                                        viewport.translation.y * baseRect.height +
                                        (insets.top - insets.bottom) * decorationGrowth,
                                    baseRect.width * viewport.scale,
                                    baseRect.height * viewport.scale};
    ScreenSceneEvaluation screen{
        fitted,
        baseRect,
        finalRect,
        manualScale,
        {offsetX, offsetY},
        std::clamp(motion.state.rotationX, -89.0, 89.0),
        std::clamp(motion.state.rotationY, -89.0, 89.0),
        motion.state.rotationZ,
        std::clamp(motion.state.perspective, 0.0, 2.0),
        motion.projectionAnchor,
        std::max(p.canvas.cornerRadius, 0.0) * scale * manualScale,
        baseBorder,
        covers ? 0 : std::max(p.canvas.cornerRadius, 0.0) * scale * manualScale * viewport.scale,
        baseBorder * viewport.scale,
        zoom,
        viewport};
    std::optional<CameraSceneEvaluation> camera;
    if (cameraAspect) {
        CameraMotionState cameraBase;
        cameraBase.layout.shape = p.camera.shape;
        cameraBase.position = p.camera.position;
        cameraBase.size = p.camera.size;
        cameraBase.roundness = p.camera.roundness;
        std::optional<CameraMotionTrack> localCamera;
        if (!cameraTrack) {
            localCamera = cameraCache.value(p.timeline.cameraMotionClips);
            cameraTrack = &*localCamera;
        }
        const auto sample =
            cameraTrack->sample(sampleTime, cameraBase, *cameraAspect, w / h, p.motion);
        camera = evaluateCamera(p.camera, sample, zoom.scale, w, h, scale);
    }
    return {screen, camera};
}
} // namespace dogsc
