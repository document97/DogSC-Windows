#include "ElementOpening.h"
#include <cmath>
namespace dogsc {
OpeningSample openingSample(OpeningSequenceElement element, const OpeningSequence &s,
                            const QVector<OpeningSequenceElement> &active, double time, double w,
                            double h) {
    const auto index = active.indexOf(element);
    if (!s.isEnabled || !(time < s.duration) || index < 0)
        return {};
    const double stagger = std::min(s.stagger, s.maximumStagger(static_cast<int>(active.size()))),
                 last = stagger * static_cast<double>(std::max(active.size() - 1, qsizetype(0))),
                 duration = std::max(s.duration - last, .18),
                 start = stagger * static_cast<double>(index),
                 linear = std::clamp((time - start) / duration, 0.0, 1.0),
                 eased = elementMotionProgress(linear, s.motionCurve),
                 opacity = elementMotionProgress(std::min(linear * 1.65, 1.0), s.motionCurve),
                 remaining = 1 - eased, rotationRemaining = std::pow(1 - linear, 1.5),
                 overshoot = 1 + 1.35 * std::pow(linear - 1, 3) + .35 * std::pow(linear - 1, 2);
    double scale = 1, rx = 0, ry = 0, perspective = 0;
    CompositionPoint offset;
    switch (s.preset) {
    case OpeningSequencePreset::converge:
        switch (element) {
        case OpeningSequenceElement::screen:
            scale = .72;
            offset = {-w * 1.05, -h * .62};
            break;
        case OpeningSequenceElement::camera:
            scale = .58;
            offset = {w * 1.12, h * .72};
            break;
        case OpeningSequenceElement::stickers:
            scale = .62;
            offset = {-w * 1.30, -h * .70};
            break;
        }
        break;
    case OpeningSequencePreset::sideSlide:
        switch (element) {
        case OpeningSequenceElement::screen:
            scale = .94;
            offset = {-w * 1.12, 0};
            break;
        case OpeningSequenceElement::camera:
            scale = .88;
            offset = {w * 1.15, 0};
            break;
        case OpeningSequenceElement::stickers:
            scale = .9;
            offset = {-w * 1.35, 0};
            break;
        }
        break;
    case OpeningSequencePreset::light3D:
        switch (element) {
        case OpeningSequenceElement::screen:
            scale = .80;
            offset = {-w * 1.05, h * .08};
            rx = 9 * rotationRemaining;
            ry = -22 * rotationRemaining;
            perspective = .72 * rotationRemaining;
            break;
        case OpeningSequenceElement::camera:
            scale = .72;
            offset = {w * 1.10, h * .16};
            break;
        case OpeningSequenceElement::stickers:
            scale = .76;
            offset = {-w * 1.30, -h * .12};
            break;
        }
        break;
    }
    return {opacity,
            scale + (std::clamp(overshoot, 0.0, 1.04) - scale) * eased,
            {offset.x * remaining, offset.y * remaining},
            rx,
            ry,
            perspective,
            remaining};
}
CompositionRect openingRect(CompositionRect r, const OpeningSample &s) {
    const double w = r.width * s.scale, h = r.height * s.scale;
    return {r.midX() - w / 2 + s.offset.x, r.midY() - h / 2 + s.offset.y, w, h};
}
StickerAnimationTransform stickerAnimationTransform(StickerAnimationPreset preset, double progress,
                                                    CompositionPoint position, double width) {
    const double p = std::clamp(progress, 0.0, 1.0), travel = 1 - p,
                 half = std::max(width, .02) / 2, leading = std::min(-.85, -half - .06),
                 trailing = std::max(1.85, 1 + half + .06), left = (leading - position.x) * travel,
                 right = (trailing - position.x) * travel, top = (leading - position.y) * travel,
                 bottom = (trailing - position.y) * travel;
    switch (preset) {
    case StickerAnimationPreset::none:
    case StickerAnimationPreset::fade:
        return {};
    case StickerAnimationPreset::pop:
        return {.72 + p * .28, {0, 0}};
    case StickerAnimationPreset::slideLeft:
        return {1, {left, 0}};
    case StickerAnimationPreset::slideRight:
        return {1, {right, 0}};
    case StickerAnimationPreset::slideUp:
        return {1, {0, top}};
    case StickerAnimationPreset::slideDown:
        return {1, {0, bottom}};
    case StickerAnimationPreset::slideTopLeft:
        return {1, {left, top}};
    case StickerAnimationPreset::slideTopRight:
        return {1, {right, top}};
    case StickerAnimationPreset::slideBottomLeft:
        return {1, {left, bottom}};
    case StickerAnimationPreset::slideBottomRight:
        return {1, {right, bottom}};
    }
    return {};
}
} // namespace dogsc
