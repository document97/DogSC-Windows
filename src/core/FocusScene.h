// RecorderCore/FocusEffect.swift evaluator. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "ProjectTimeline.h"
namespace dogsc {
struct FrameFocusScene {
    bool operator==(const FrameFocusScene &) const = default;
    FocusEffect effect;
    CompositionPoint center;
    double progress = 0;
};
std::optional<FrameFocusScene> evaluateFocusScene(std::optional<ZoomClip> zoom,
                                                  std::optional<ScreenMotionClip> screen,
                                                  CompositionPoint zoomFocus, NormalizedCrop crop,
                                                  std::optional<CompositionPoint> pointer,
                                                  double time, const MotionStyle &motion);
} // namespace dogsc
