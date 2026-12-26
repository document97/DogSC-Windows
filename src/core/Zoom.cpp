#include "Zoom.h"
#include "JsonContract.h"
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
const QStringList easings{"线性", "二次方缓动", "三次方缓动", "五次平滑", "弹簧", "自定义曲线"};
double unit(double x) {
    return std::clamp(x, 0.0, 1.0);
}
double interpolate(double a, double b, double t) {
    return a + (b - a) * t;
}
CompositionPoint mix(CompositionPoint a, CompositionPoint b, double t) {
    return {interpolate(a.x, b.x, t), interpolate(a.y, b.y, t)};
}
bool order(const ZoomClip &a, const ZoomClip &b) {
    return a.startTime != b.startTime ? a.startTime < b.startTime : a.id.toUpper() < b.id.toUpper();
}
CompositionPoint targetFocus(const ZoomClip &clip, std::optional<CompositionPoint> automatic) {
    return constrainedPoint(
        clip.origin == ZoomOrigin::automatic && automatic ? *automatic : clip.focus, 0);
}
double spring(double value, const MotionStyle &motion) {
    const double t = unit(value);
    if (t <= 0 || t >= 1)
        return t;
    const double mass = std::max(motion.screenSpringMass, .01),
                 stiffness = std::max(motion.screenSpringStiffness, .01),
                 damping = std::max(motion.screenSpringDamping, .01);
    const double omega0 = std::sqrt(stiffness / mass),
                 zeta = std::min(damping / (2 * std::sqrt(stiffness * mass)), .9999),
                 omegaD = omega0 * std::sqrt(std::max(1 - zeta * zeta,
                                                      std::numeric_limits<double>::denorm_min()));
    auto response = [&](double seconds) {
        return 1 - std::exp(-zeta * omega0 * seconds) *
                       (std::cos(omegaD * seconds) +
                        zeta * omega0 / omegaD * std::sin(omegaD * seconds));
    };
    return unit(response(t * .72) / response(.72));
}
ZoomBezierCurve decodeCurve(const QJsonObject &o) {
    return {json::requiredNumber(o, "x1"), json::requiredNumber(o, "y1"),
            json::requiredNumber(o, "x2"), json::requiredNumber(o, "y2")};
}
} // namespace
CompositionPoint constrainedPoint(CompositionPoint p, double inset) {
    const double safe = std::clamp(inset, 0.0, .5);
    return {std::clamp(p.x, safe, 1 - safe), std::clamp(p.y, safe, 1 - safe)};
}
bool FocusEffect::isValid() const {
    for (double v : {center.x, center.y, blur, softness, dimming})
        if (!std::isfinite(v) || v < 0 || v > 1)
            return false;
    return (!angleDegrees ||
            (std::isfinite(*angleDegrees) && *angleDegrees >= 0 && *angleDegrees <= 360)) &&
           std::isfinite(size) && size >= .1 && size <= 1;
}
double FocusEffect::normalizedAngle(double degrees) {
    const double result = std::fmod(degrees, 360);
    return result < 0 ? result + 360 : result;
}
FocusEffect FocusEffect::linear() {
    FocusEffect effect;
    effect.shape = FocusEffectShape::linear;
    effect.angleDegrees = 0;
    effect.target = FocusEffectTarget::fixed;
    effect.size = .32;
    effect.dimming = 0;
    return effect;
}
FocusEffect FocusEffect::decode(const QJsonObject &o) {
    using namespace json;
    FocusEffect effect;
    if (present(o, "shape"))
        effect.shape = enumeration(o, "shape", {"radial", "linear"}, FocusEffectShape::radial);
    effect.angleDegrees = optionalNumber(o, "angleDegrees");
    effect.target = static_cast<FocusEffectTarget>(
        choice(requiredString(o, "target"), {"animation", "pointer", "fixed"}, "focus.target"));
    effect.center = point(o, "center", {});
    if (!present(o, "center"))
        fail("focus.center");
    effect.size = requiredNumber(o, "size");
    effect.blur = requiredNumber(o, "blur");
    effect.softness = requiredNumber(o, "softness");
    effect.dimming = requiredNumber(o, "dimming");
    return effect;
}
QJsonObject FocusEffect::encode() const {
    QJsonObject result{{"target", json::label(target, {"animation", "pointer", "fixed"})},
                       {"center", json::encodePoint(center)},
                       {"size", size},
                       {"blur", blur},
                       {"softness", softness},
                       {"dimming", dimming}};
    if (shape)
        result["shape"] = json::label(*shape, {"radial", "linear"});
    json::encodeOptional(result, "angleDegrees", angleDegrees);
    return result;
}
double ZoomClip::requestedExitDuration(double defaultTransition) const {
    return preferredExitDuration.value_or(exitDuration > .0001 ? exitDuration
                                                               : std::max(defaultTransition, 0.0));
}
void ZoomClip::preserveTransitionIntent(double defaultTransition) {
    if (!preferredEnterDuration)
        preferredEnterDuration = enterDuration;
    if (!preferredExitDuration)
        preferredExitDuration = requestedExitDuration(defaultTransition);
}
void ZoomClip::normalize() {
    startTime = std::max(startTime, 0.0);
    endTime = std::max(endTime, startTime);
    scale = std::max(scale, 1.0);
    focus = constrainedPoint(focus, 0);
    enterDuration = std::clamp(enterDuration, 0.0, 5.0);
    exitDuration = std::clamp(exitDuration, 0.0, 5.0);
    enterProgressOffset = unit(enterProgressOffset);
    exitProgressOffset = unit(exitProgressOffset);
}
ZoomClip ZoomClip::decode(const QJsonObject &o) {
    using namespace json;
    ZoomClip clip;
    clip.id = uuid(o, "id", true);
    clip.startTime = requiredNumber(o, "startTime");
    clip.endTime = requiredNumber(o, "endTime");
    clip.scale = number(o, "scale", 1.6);
    clip.focus = point(o, "focus", {.5, .5});
    clip.origin = enumeration(o, "origin", {"automatic", "manual"}, ZoomOrigin::manual);
    const QString paceStr = string(o, "paceMode");
    clip.paceMode = (paceStr == QStringLiteral("缓缓推进") || paceStr == QLatin1String("slowPush"))
                        ? MotionPaceMode::slowPush
                        : MotionPaceMode::hold;
    clip.easing = enumeration(o, "easing", easings, ZoomEasingPreset::cubic);
    if (present(o, "customCurve"))
        clip.customCurve = decodeCurve(object(o, "customCurve"));
    clip.enterDuration = number(o, "enterDuration", .55);
    clip.exitDuration = number(o, "exitDuration", .55);
    clip.enterProgressOffset = number(o, "enterProgressOffset", 0);
    clip.exitProgressOffset = number(o, "exitProgressOffset", 0);
    if (present(o, "focusEffect"))
        clip.focusEffect = FocusEffect::decode(object(o, "focusEffect"));
    if (present(o, "lens") && o.value("lens").isObject()) {
        clip.lens = RecordingLens::decode(o.value("lens").toObject());
        clip.lensComponents = static_cast<uint32_t>(std::clamp<qint64>(
            integer(o, "lensComponents", LensComponents::appearance), 0, LensComponents::all));
    }
    clip.preferredEnterDuration = optionalNumber(o, "preferredEnterDuration");
    clip.preferredExitDuration = optionalNumber(o, "preferredExitDuration");
    clip.normalize();
    return clip;
}
QJsonObject ZoomClip::encode() const {
    QJsonObject result{{"id", id},
                       {"startTime", startTime},
                       {"endTime", endTime},
                       {"scale", scale},
                       {"focus", json::encodePoint(focus)},
                       {"origin", json::label(origin, {"automatic", "manual"})},
                       {"easing", json::label(easing, easings)},
                       {"customCurve", QJsonObject{{"x1", customCurve.x1},
                                                   {"y1", customCurve.y1},
                                                   {"x2", customCurve.x2},
                                                   {"y2", customCurve.y2}}},
                       {"enterDuration", enterDuration},
                       {"exitDuration", exitDuration},
                       {"enterProgressOffset", enterProgressOffset},
                       {"exitProgressOffset", exitProgressOffset}};
    if (paceMode == MotionPaceMode::slowPush)
        result["paceMode"] = QStringLiteral("缓缓推进");
    if (focusEffect)
        result["focusEffect"] = focusEffect->encode();
    if (lens && lensComponents != LensComponents::none) {
        result["lens"] = lens->encode();
        if (lensComponents != LensComponents::appearance)
            result["lensComponents"] = qint64(lensComponents);
    }
    json::encodeOptional(result, "preferredEnterDuration", preferredEnterDuration);
    json::encodeOptional(result, "preferredExitDuration", preferredExitDuration);
    return result;
}
double zoomEasedProgress(double value, ZoomEasingPreset preset, const ZoomBezierCurve &custom,
                         const MotionStyle &motion) {
    const double t = unit(value);
    switch (preset) {
    case ZoomEasingPreset::linear:
        return ZoomBezierCurve(0, 0, 1, 1).value(t);
    case ZoomEasingPreset::quadratic:
        return ZoomBezierCurve(.45, 0, .55, 1).value(t);
    case ZoomEasingPreset::cubic:
        return ZoomBezierCurve(.65, 0, .35, 1).value(t);
    case ZoomEasingPreset::quintic:
        return ZoomBezierCurve(.82, 0, .18, 1).value(t);
    case ZoomEasingPreset::spring:
        return spring(t, motion);
    case ZoomEasingPreset::custom:
        return custom.value(t);
    }
    return t;
}
CompositionPoint ZoomViewportTransform::applying(CompositionPoint p) const {
    return {.5 + scale * (p.x - .5) + translation.x, .5 + scale * (p.y - .5) + translation.y};
}
ZoomViewportTransform ZoomViewportTransform::make(const ZoomSample &sample, NormalizedCrop crop,
                                                  std::optional<CompositionRect> visible) {
    if (sample.manualViewportTransition) {
        const auto &t = *sample.manualViewportTransition;
        const auto from = make({t.fromScale, t.fromFocus, 1, t.fromScale, std::nullopt}, crop,
                               visible),
                   to = make({t.toScale, t.toFocus, 1, t.toScale, std::nullopt}, crop, visible);
        const double progress = unit(t.progress);
        return {interpolate(from.scale, to.scale, progress),
                mix(from.translation, to.translation, progress)};
    }
    const double scale = std::clamp(sample.scale, 1.0, 6.0);
    const auto safe = crop.clamped();
    const CompositionPoint local = constrainedPoint(
        {(sample.focus.x - safe.x) / safe.width, (sample.focus.y - safe.y) / safe.height}, 0);
    const auto desired = mix(local, constrainedPoint(local, .30), unit(sample.framingProgress));
    CompositionPoint translation{desired.x - (.5 + scale * (local.x - .5)),
                                 desired.y - (.5 + scale * (local.y - .5))};
    if (visible) {
        translation.x =
            std::min(std::max(translation.x, visible->x + visible->width - .5 - scale / 2),
                     visible->x - .5 + scale / 2);
        translation.y =
            std::min(std::max(translation.y, visible->y + visible->height - .5 - scale / 2),
                     visible->y - .5 + scale / 2);
    }
    return {scale, translation};
}
QVector<ZoomClip> resolveZoomTransitions(const QVector<ZoomClip> &animations, double duration) {
    if (!std::isfinite(duration) || duration <= 0)
        return {};
    QVector<ZoomClip> ordered;
    for (const auto &clip : animations)
        if (clip.startTime < duration && clip.duration() > .001)
            ordered.push_back(clip);
    std::sort(ordered.begin(), ordered.end(), order);
    QVector<ZoomClip> result;
    for (qsizetype i = 0; i < ordered.size(); ++i) {
        auto clip = ordered[i];
        const auto authored = clip;
        const double enter = std::max(clip.requestedEnterDuration(), 0.0),
                     exit = std::max(clip.requestedExitDuration(), 0.0);
        if (i + 1 < ordered.size()) {
            const double gap = std::max(ordered[i + 1].startTime - clip.endTime, 0.0);
            clip.exitDuration = gap <= zoomAdjacencyTolerance ? 0 : std::min(exit, gap);
        } else {
            const double available = std::max(duration - clip.startTime, 0.0),
                         reserved = std::min(
                             exit, std::max(available - std::min(enter, available * .5), 0.0));
            clip.endTime = std::min(clip.endTime, duration - reserved);
            if (clip.endTime < authored.endTime - 1e-6)
                clip.exitProgressOffset = 0;
            clip.exitDuration = std::min(exit, std::max(duration - clip.endTime, 0.0));
        }
        clip.enterDuration =
            clip.paceMode == MotionPaceMode::slowPush ? clip.duration() : std::min(enter, clip.duration());
        result.push_back(clip);
    }
    return result;
}
ZoomTrack::ZoomTrack(QVector<ZoomClip> authored, std::optional<double> duration)
    : m_authored(std::move(authored)), m_duration(duration) {
    m_animations = duration ? resolveZoomTransitions(m_authored, *duration) : m_authored;
    bool repair = false;
    for (qsizetype i = 0; i < m_animations.size(); ++i)
        if (m_animations[i].duration() <= .001 ||
            (i > 0 && order(m_animations[i], m_animations[i - 1])))
            repair = true;
    if (repair) {
        m_animations.erase(std::remove_if(m_animations.begin(), m_animations.end(),
                                          [](const auto &c) { return c.duration() <= .001; }),
                           m_animations.end());
        std::sort(m_animations.begin(), m_animations.end(), order);
    }
    double maximum = -std::numeric_limits<double>::infinity();
    for (qsizetype i = 0; i < m_animations.size(); ++i) {
        const auto &clip = m_animations[i];
        if (!m_indices.contains(clip.id))
            m_indices.insert(clip.id, i);
        maximum = std::max(maximum, clip.effectEndTime());
        m_prefixMaximumEnd.push_back(maximum);
    }
}
ZoomTrack ZoomTrack::bounded(std::optional<double> duration) const {
    if (!duration || duration == m_duration)
        return *this;
    return ZoomTrack(m_authored, duration);
}
std::optional<qsizetype> ZoomTrack::activeIndex(double time) const {
    if (!std::isfinite(time) || m_animations.isEmpty())
        return std::nullopt;
    auto upper = std::upper_bound(m_animations.begin(), m_animations.end(), time,
                                  [](double t, const auto &clip) { return t < clip.startTime; });
    if (upper == m_animations.begin())
        return std::nullopt;
    qsizetype index = upper - m_animations.begin() - 1;
    for (;;) {
        const auto &clip = m_animations[index];
        if (time >= clip.startTime && time <= clip.effectEndTime())
            return index;
        if (index <= 0 || m_prefixMaximumEnd[index - 1] < time)
            return std::nullopt;
        --index;
    }
}
std::optional<ZoomClip> ZoomTrack::activeClip(double time) const {
    const auto index = activeIndex(time);
    return index ? std::optional{m_animations[*index]} : std::nullopt;
}
std::optional<ZoomClip> ZoomTrack::adjacentPrevious(const ZoomClip &clip) const {
    const auto index = m_indices.constFind(clip.id);
    if (index == m_indices.end() || *index <= 0)
        return std::nullopt;
    const auto &previous = m_animations[*index - 1];
    return std::abs(previous.endTime - clip.startTime) <= zoomAdjacencyTolerance
               ? std::optional{previous}
               : std::nullopt;
}
ZoomSample ZoomTrack::sample(double time, const MotionStyle &motion,
                             std::optional<CompositionPoint> automaticFocus,
                             std::optional<CompositionPoint> inheritedFocus, bool reanchor) const {
    const auto index = activeIndex(time);
    if (!index)
        return {};
    const auto &clip = m_animations[*index];
    const auto focus = targetFocus(clip, automaticFocus);
    const auto previous = adjacentPrevious(clip);
    const bool isSlowPush = clip.paceMode == MotionPaceMode::slowPush;
    const double requested = isSlowPush ? clip.duration()
                                        : (previous && clip.enterDuration <= .001
                                               ? motion.defaultZoomTransitionDuration
                                               : clip.enterDuration),
                 enter = std::min(requested, clip.duration());
    double progress;
    if (enter > .001 && (isSlowPush ? time <= clip.endTime : time < clip.startTime + enter)) {
        const double local = std::clamp((time - clip.startTime) / enter, 0.0, 1.0),
                     offset = reanchor ? 0 : clip.enterProgressOffset,
                     linear = offset + (1 - offset) * local;
        progress = isSlowPush
                       ? ZoomBezierCurve(.28, .08, .72, .92).value(linear)
                       : zoomEasedProgress(linear, clip.easing, clip.customCurve, motion);
    } else if (time <= clip.endTime)
        progress = 1;
    else if (clip.exitDuration > .001) {
        const double local = (time - clip.endTime) / clip.exitDuration;
        progress =
            1 - zoomEasedProgress(clip.exitProgressOffset + (1 - clip.exitProgressOffset) * local,
                                  clip.easing, clip.customCurve, motion);
    } else
        progress = 0;
    if (previous && time <= clip.endTime) {
        const auto inherited = targetFocus(*previous, inheritedFocus);
        const double scale = interpolate(previous->scale, clip.scale, progress);
        std::optional<ManualZoomViewportTransition> transition;
        if (clip.origin == ZoomOrigin::manual)
            transition = ManualZoomViewportTransition{previous->scale, inherited, clip.scale,
                                                      clip.focus, progress};
        return {scale, mix(inherited, focus, progress), 1, scale, transition};
    }
    return {interpolate(1, clip.scale, progress), focus, progress, clip.scale, std::nullopt};
}
} // namespace dogsc
