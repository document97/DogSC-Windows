// RecorderCore/CompositionScene.swift. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "CameraMotion.h"
#include "RecorderProject.h"
#include "ScreenMotion.h"
namespace dogsc {
struct ScreenDecorationInsets {
    double top = 0, right = 0, bottom = 0, left = 0;
};
ScreenDecorationInsets decorationInsetsAtScaleOne(ScreenFrameStyle style, double frameScale,
                                                  double toolbarScale, double fittedWidth,
                                                  double fittedHeight, double styleScale);
struct ScreenSceneEvaluation {
    CompositionRect fittedRect, baseRect, finalRect;
    double manualScale = 1;
    CompositionPoint manualOffset;
    double rotationX = 0, rotationY = 0, rotationZ = 0, perspective = 0;
    CompositionPoint projectionAnchor{.5, .5};
    double baseCornerRadius = 0, baseBorderWidth = 0, finalCornerRadius = 0, finalBorderWidth = 0;
    ZoomSample zoom;
    ZoomViewportTransform viewport;
    ProjectedScreenQuad projectedQuad() const;
};
struct CameraSceneEvaluation {
    CompositionRect rect;
    double cornerRadius = 0, borderWidth = 0, zoomScale = 1, opacity = 1, fullscreenProgress = 0;
};
struct CompositionSceneEvaluation {
    ScreenSceneEvaluation screen;
    std::optional<CameraSceneEvaluation> camera;
};
double canonicalStyleScale(double width, double height);
CameraSceneEvaluation evaluateCamera(const CameraStyle &style, const CameraMotionSample &sample,
                                     double screenZoomScale, double canvasWidth,
                                     double canvasHeight, double styleScale = 1);
CompositionSceneEvaluation evaluateComposition(
    const RecorderProject &project, double time, double canvasWidth, double canvasHeight,
    double sourceAspectRatio, std::optional<double> cameraAspectRatio = std::nullopt,
    double styleScale = 1, std::optional<CompositionPoint> automaticFocus = std::nullopt,
    std::optional<CompositionPoint> inheritedFocus = std::nullopt,
    bool reanchorAutomaticEntry = false, const ZoomTrack *zoomTrack = nullptr,
    const ScreenMotionTrack *screenTrack = nullptr, const CameraMotionTrack *cameraTrack = nullptr,
    std::optional<CompositionPoint> screenAutomaticFocus = std::nullopt,
    std::optional<CompositionPoint> screenInheritedFocus = std::nullopt);
} // namespace dogsc
