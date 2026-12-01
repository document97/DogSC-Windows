// RecorderCore/AutoZoomPlanner.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Zoom.h"
#include <functional>
namespace dogsc {
struct PointerClick {
    double time = 0;
    CompositionPoint location;
};
struct AutoZoomSettings {
    double zoomScale = 1.6, enterDuration = .7, holdDuration = .9, exitDuration = .7,
           clickGroupGap = 1.4, safeInset = .12;
    ZoomEasingPreset easing = ZoomEasingPreset::spring;
};
namespace AutoZoomPlanner {
QVector<ZoomClip> makeAnimations(QVector<PointerClick>, AutoZoomSettings settings = {});
QVector<ZoomClip> makeAnimations(const QVector<PointerEvent> &, double zoomScale = 1.6,
                                 ZoomEasingPreset easing = ZoomEasingPreset::spring,
                                 double transitionDuration = .7);
QVector<ZoomClip>
repairingLegacyAutomaticAnimations(const QVector<ZoomClip> &, const QVector<PointerEvent> &,
                                   ZoomEasingPreset easing = ZoomEasingPreset::cubic,
                                   double transitionDuration = .7);
QVector<ZoomClip> clipped(const QVector<ZoomClip> &, double duration);
} // namespace AutoZoomPlanner
struct RecordingPointerFinalizationResult {
    QVector<PointerEvent> events;
    QVector<ZoomClip> automaticZoomAnimations;
};
RecordingPointerFinalizationResult finalizeRecordingPointer(
    QVector<PointerEvent>, double startOffset, double sourceStartTime, bool createsAutomaticZooms,
    ZoomEasingPreset easing, double transitionDuration,
    const std::function<bool()> &cancelled = [] { return false; });
} // namespace dogsc
