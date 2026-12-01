// FrameScene.swift screenDecoration and overlayEffectProgress.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "CompositionScene.h"
namespace dogsc {
enum class FrameScreenChromeKind {
    window,
    browser,
    devicePhonePortrait,
    devicePhoneLandscape,
    deviceTabletPortrait,
    deviceTabletLandscape
};
struct FrameScreenChromeScene {
    bool operator==(const FrameScreenChromeScene &) const = default;
    FrameScreenChromeKind kind = FrameScreenChromeKind::window;
    CompositionRect outerRect, toolbarRect, contentRect;
    double outerCornerRadius = 0, contentCornerRadius = 0;
    HexColor surfaceColor, toolbarColor, separatorColor, fieldColor, glyphColor;
    QString title, browserAddress;
};
std::optional<FrameScreenChromeScene>
evaluateScreenDecoration(const CanvasStyle &style, const ScreenSceneEvaluation &geometry,
                         double styleScale, double groupScale = 1);
double overlayEffectProgress(const OverlayTiming &timing, MosaicTransitionStyle style,
                             double enterDuration, double exitDuration, double time);
} // namespace dogsc
