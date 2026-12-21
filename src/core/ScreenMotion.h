// RecorderCore/ScreenMotion.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectTimeline.h"
namespace dogsc {
struct ScreenAnchorViewport {
    double canvasWidth = 0, canvasHeight = 0, fittedWidth = 0, fittedHeight = 0;
    double borderWidthAtScaleOne = 0, decorationTopAtScaleOne = 0, decorationRightAtScaleOne = 0,
           decorationBottomAtScaleOne = 0, decorationLeftAtScaleOne = 0;
};
struct ScreenMotionSample {
    ScreenMotionState state;
    std::optional<CompositionPoint> manualOffset;
    CompositionPoint projectionAnchor;
};
class ScreenMotionTrack {
  public:
    explicit ScreenMotionTrack(QVector<ScreenMotionClip> clips);
    const QVector<ScreenMotionClip> &clips() const {
        return m_clips;
    }
    std::optional<ScreenMotionClip> activeClip(double time) const;
    std::optional<ScreenMotionClip> adjacentPrevious(const ScreenMotionClip &clip) const;
    ScreenMotionSample
    sampleLayout(double time, const ScreenMotionState &base, const MotionStyle &motion = {},
                 std::optional<ScreenAnchorViewport> viewport = std::nullopt,
                 std::optional<CompositionPoint> automaticFocus = std::nullopt,
                 std::optional<CompositionPoint> inheritedAutomaticFocus = std::nullopt) const;
    ScreenMotionState
    sample(double time, const ScreenMotionState &base, const MotionStyle &motion = {},
           std::optional<ScreenAnchorViewport> viewport = std::nullopt,
           std::optional<CompositionPoint> automaticFocus = std::nullopt,
           std::optional<CompositionPoint> inheritedAutomaticFocus = std::nullopt) const {
        return sampleLayout(time, base, motion, viewport, automaticFocus, inheritedAutomaticFocus)
            .state;
    }

  private:
    QVector<ScreenMotionClip> m_clips;
    bool m_indexed = false;
    std::optional<qsizetype> lastStarted(double time) const;
    bool touchesNext(qsizetype index) const;
    std::optional<ScreenMotionSample>
    returnFalloff(qsizetype index, const ScreenMotionState &base, double time,
                  const MotionStyle &motion, std::optional<ScreenAnchorViewport> viewport,
                  std::optional<CompositionPoint> automaticFocus = std::nullopt) const;
    ScreenMotionSample
    scanningSample(double time, const ScreenMotionState &base, const MotionStyle &motion,
                   std::optional<ScreenAnchorViewport> viewport,
                   std::optional<CompositionPoint> automaticFocus = std::nullopt,
                   std::optional<CompositionPoint> inheritedAutomaticFocus = std::nullopt) const;
};

// RecorderCore/ScreenMotionCreationStyle.swift: reusable appearance and
// transition settings independent of clip placement, identity, and camera groups.
struct ScreenMotionCreationStyle {
    bool operator==(const ScreenMotionCreationStyle &) const = default;
    ScreenMotionState target;
    std::optional<FocusEffect> focusEffect;
    ZoomOrigin origin = ZoomOrigin::manual;
    bool dynamicTilt = false;
    MotionPaceMode paceMode = MotionPaceMode::hold;
    ZoomEasingPreset easing = ZoomEasingPreset::cubic;
    ZoomBezierCurve customCurve{.65, 0, .35, 1};
    double leadInDuration = .7;
    double returnDuration = .7;

    static ScreenMotionCreationStyle fromClip(const ScreenMotionClip &clip);
    bool isValid() const;
    ScreenMotionClip makeClip(TransitionTiming timing) const;
    static std::optional<ScreenMotionCreationStyle> decode(const QJsonObject &object);
    QJsonObject encode() const;
};
} // namespace dogsc
