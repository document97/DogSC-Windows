#include "FocusScene.h"
namespace dogsc {
std::optional<FrameFocusScene> evaluateFocusScene(std::optional<ZoomClip> zoom,
                                                  std::optional<ScreenMotionClip> screen,
                                                  CompositionPoint zoomFocus, NormalizedCrop crop,
                                                  std::optional<CompositionPoint> pointer,
                                                  double time, const MotionStyle &motion) {
    FocusEffect effect;
    CompositionPoint anchor;
    TransitionTiming timing;
    bool holds = false;
    if (screen && screen->focusEffect) {
        effect = *screen->focusEffect;
        if (!effect.shape) {
            effect.shape = FocusEffectShape::linear;
            effect.target = FocusEffectTarget::fixed;
            effect.dimming = 0;
        }
        anchor = {crop.x + screen->target.position.x * crop.width,
                  crop.y + screen->target.position.y * crop.height};
        timing = screen->timing;
        holds = timing.returnDuration == 0;
    } else if (zoom && zoom->focusEffect) {
        effect = *zoom->focusEffect;
        anchor = zoomFocus;
        timing.startTime = zoom->startTime;
        timing.duration = zoom->duration();
        timing.leadInDuration = zoom->enterDuration;
        timing.easing = zoom->easing;
        timing.customCurve = zoom->customCurve;
        timing.returnDuration = zoom->exitDuration;
        timing.leadInProgressOffset = zoom->enterProgressOffset;
        timing.returnProgressOffset = zoom->exitProgressOffset;
    } else
        return std::nullopt;
    if (!effect.isValid() || !(effect.blur > 0 || effect.dimming > 0) ||
        !(time >= timing.startTime))
        return std::nullopt;
    const double enter = std::min(timing.leadInDuration, timing.duration);
    double linear = 0, amount = 0;
    bool exiting = false;
    if (enter > 0 && time < timing.startTime + enter)
        linear = timing.leadInProgressOffset +
                 (1 - timing.leadInProgressOffset) * (time - timing.startTime) / enter;
    else if (time < timing.endTime())
        amount = 1;
    else if (timing.returnDuration > 0) {
        linear = timing.returnProgressOffset + (1 - timing.returnProgressOffset) *
                                                   (time - timing.endTime()) /
                                                   timing.returnDuration;
        exiting = true;
    } else
        amount = holds ? 1 : 0;
    if (amount != 1) {
        // No-return hold is already resolved; a completed zero-return zoom has no effect.
        if (time >= timing.endTime() && timing.returnDuration <= 0 && !holds)
            return std::nullopt;
        const double eased = zoomEasedProgress(std::clamp(linear, 0.0, 1.0), timing.easing,
                                               timing.customCurve, motion);
        amount = std::clamp(exiting ? 1 - eased : eased, 0.0, 1.0);
    }
    if (!(amount > 0))
        return std::nullopt;
    CompositionPoint center = anchor;
    if (effect.target == FocusEffectTarget::pointer)
        center = pointer.value_or(anchor);
    else if (effect.target == FocusEffectTarget::fixed)
        center = effect.center;
    return FrameFocusScene{effect, constrainedPoint(center, 0), amount};
}
} // namespace dogsc
