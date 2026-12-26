// RecorderCore/ZoomAnimation.swift, ZoomTransitionResolution.swift and FocusEffect.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStyle.h"
#include <QHash>
#include <QUuid>
namespace dogsc {
enum class FocusEffectTarget { animation, pointer, fixed };
enum class FocusEffectShape { radial, linear };
struct FocusEffect {
    bool operator==(const FocusEffect &) const = default;
    std::optional<FocusEffectShape> shape;
    std::optional<double> angleDegrees;
    FocusEffectTarget target = FocusEffectTarget::animation;
    CompositionPoint center{.5, .5};
    double size = .45, blur = .35, softness = .5, dimming = .18;
    bool isValid() const;
    double clearHalfWidth(double shortEdge) const {
        return shortEdge * size / 2;
    }
    double featherWidth(double shortEdge) const {
        return std::max(shortEdge * softness * .4, 1.0);
    }
    static double normalizedAngle(double degrees);
    static FocusEffect linear();
    static FocusEffect decode(const QJsonObject &object);
    QJsonObject encode() const;
};
enum class ZoomOrigin { automatic, manual };
enum class MotionPaceMode { hold, slowPush };
struct ZoomClip {
    bool operator==(const ZoomClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    double startTime = 0, endTime = 0, scale = 1.6;
    CompositionPoint focus{.5, .5};
    ZoomOrigin origin = ZoomOrigin::manual;
    MotionPaceMode paceMode = MotionPaceMode::hold;
    ZoomEasingPreset easing = ZoomEasingPreset::cubic;
    ZoomBezierCurve customCurve{.65, 0, .35, 1};
    double enterDuration = .7, exitDuration = .7, enterProgressOffset = 0, exitProgressOffset = 0;
    std::optional<FocusEffect> focusEffect;
    std::optional<RecordingLens> lens;
    uint32_t lensComponents = 0;
    std::optional<double> preferredEnterDuration, preferredExitDuration;
    double duration() const {
        return std::max(endTime - startTime, 0.0);
    }
    double effectEndTime() const {
        return endTime + exitDuration;
    }
    double requestedEnterDuration() const {
        return preferredEnterDuration.value_or(enterDuration);
    }
    double requestedExitDuration(double defaultTransition = .7) const;
    void preserveTransitionIntent(double defaultTransition = .7);
    void normalize();
    static ZoomClip decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct ManualZoomViewportTransition {
    double fromScale = 1;
    CompositionPoint fromFocus{.5, .5};
    double toScale = 1;
    CompositionPoint toFocus{.5, .5};
    double progress = 0;
};
struct ZoomSample {
    double scale = 1;
    CompositionPoint focus{.5, .5};
    double framingProgress = 0, targetScale = 1;
    std::optional<ManualZoomViewportTransition> manualViewportTransition;
};
struct ZoomViewportTransform {
    static constexpr double focusEdgeInset = 0, compositionGuideInset = .12,
                            framingTargetInset = .30;
    double scale = 1;
    CompositionPoint translation;
    CompositionPoint applying(CompositionPoint point) const;
    static ZoomViewportTransform make(const ZoomSample &sample, NormalizedCrop crop = {},
                                      std::optional<CompositionRect> visible = std::nullopt);
};
constexpr double zoomAdjacencyTolerance = 1.0 / 120;
CompositionPoint constrainedPoint(CompositionPoint point, double inset);
double zoomEasedProgress(double value, ZoomEasingPreset preset,
                         const ZoomBezierCurve &custom = {.65, 0, .35, 1},
                         const MotionStyle &motion = {});
QVector<ZoomClip> resolveZoomTransitions(const QVector<ZoomClip> &animations,
                                         double outputDuration);
class ZoomTrack {
  public:
    explicit ZoomTrack(QVector<ZoomClip> animations,
                       std::optional<double> outputDuration = std::nullopt);
    const QVector<ZoomClip> &animations() const {
        return m_animations;
    }
    std::optional<ZoomClip> activeClip(double time) const;
    std::optional<ZoomClip> adjacentPrevious(const ZoomClip &clip) const;
    ZoomSample sample(double time, const MotionStyle &motion = {},
                      std::optional<CompositionPoint> automaticFocus = std::nullopt,
                      std::optional<CompositionPoint> inheritedAutomaticFocus = std::nullopt,
                      bool reanchorAutomaticEntry = false) const;
    ZoomTrack bounded(std::optional<double> duration) const;

  private:
    QVector<ZoomClip> m_authored, m_animations;
    QVector<double> m_prefixMaximumEnd;
    QHash<QString, qsizetype> m_indices;
    std::optional<double> m_duration;
    std::optional<qsizetype> activeIndex(double time) const;
};
} // namespace dogsc
