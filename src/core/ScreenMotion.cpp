#include "ScreenMotion.h"
#include "JsonContract.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
namespace {
enum class Framing { placement, focus };
double mix(double a, double b, double t) {
    return a + (b - a) * t;
}
double mixAngle(double from, double to, double t) {
    double delta = std::fmod(to - from, 360);
    if (delta > 180)
        delta -= 360;
    if (delta < -180)
        delta += 360;
    return from + delta * t;
}
bool valid(const TransitionTiming &t) {
    return std::isfinite(t.startTime) && std::isfinite(t.duration) && t.duration > 0;
}
CompositionPoint directOffset(const ScreenMotionState &s, const ScreenAnchorViewport &v,
                              Framing framing) {
    const double scale = s.scale, w = v.fittedWidth * scale, h = v.fittedHeight * scale,
                 border = v.borderWidthAtScaleOne * scale,
                 left = border + v.decorationLeftAtScaleOne * scale,
                 right = border + v.decorationRightAtScaleOne * scale,
                 top = border + v.decorationTopAtScaleOne * scale,
                 bottom = border + v.decorationBottomAtScaleOne * scale;
    double cx = 0, cy = 0;
    if (framing == Framing::placement) {
        cx = s.position.x * (v.canvasWidth - w - left - right) + w / 2 + left;
        cy = s.position.y * (v.canvasHeight - h - top - bottom) + h / 2 + top;
    } else {
        const auto focus = constrainedPoint(s.position, 0);
        const double recenter = std::clamp((scale - 1) / 2, 0.0, 1.0) * .62;
        const double boundedX = left + focus.x * std::max(v.canvasWidth - left - right, 0.0);
        const double boundedY = top + focus.y * std::max(v.canvasHeight - top - bottom, 0.0);
        const double targetX = mix(boundedX, (v.canvasWidth + left - right) / 2, recenter);
        const double targetY = mix(boundedY, (v.canvasHeight + top - bottom) / 2, recenter);
        cx = targetX + (.5 - focus.x) * w;
        cy = targetY + (.5 - focus.y) * h;
    }
    return {cx - v.canvasWidth / 2, cy - v.canvasHeight / 2};
}
ScreenMotionSample layout(const ScreenMotionState &s, std::optional<ScreenAnchorViewport> v,
                          Framing f) {
    return {s, v ? std::optional{directOffset(s, *v, f)} : std::nullopt, s.position};
}
ScreenMotionSample interpolate(const ScreenMotionState &from, const ScreenMotionState &to,
                               double progress, std::optional<ScreenAnchorViewport> v,
                               Framing fromFraming, Framing toFraming,
                               std::optional<CompositionPoint> inheritedAnchor,
                               CompositionPoint anchor) {
    const double t = std::clamp(progress, 0.0, 1.0);
    CompositionPoint position;
    if (v) {
        const double w0 = from.scale * v->fittedWidth, w1 = to.scale * v->fittedWidth,
                     w = mix(w0, w1, t);
        const double h0 = from.scale * v->fittedHeight, h1 = to.scale * v->fittedHeight,
                     h = mix(h0, h1, t);
        const double ux =
            mix(from.position.x * (v->canvasWidth - w0), to.position.x * (v->canvasWidth - w1), t);
        const double uy = mix(from.position.y * (v->canvasHeight - h0),
                              to.position.y * (v->canvasHeight - h1), t);
        const double dx = v->canvasWidth - w, dy = v->canvasHeight - h;
        position = {std::abs(dx) > .001 ? ux / dx : mix(from.position.x, to.position.x, t),
                    std::abs(dy) > .001 ? uy / dy : mix(from.position.y, to.position.y, t)};
    } else
        position = {mix(from.position.x, to.position.x, t), mix(from.position.y, to.position.y, t)};
    ScreenMotionState state{position,
                            mix(from.scale, to.scale, t),
                            mixAngle(from.rotationX, to.rotationX, t),
                            mixAngle(from.rotationY, to.rotationY, t),
                            mixAngle(from.rotationZ, to.rotationZ, t),
                            mix(from.perspective, to.perspective, t)};
    std::optional<CompositionPoint> offset;
    if (v) {
        const auto a = directOffset(from, *v, fromFraming), b = directOffset(to, *v, toFraming);
        offset = CompositionPoint{mix(a.x, b.x, t), mix(a.y, b.y, t)};
    }
    if (inheritedAnchor)
        anchor = {mix(inheritedAnchor->x, anchor.x, t), mix(inheritedAnchor->y, anchor.y, t)};
    return {state, offset, anchor};
}
ScreenMotionSample entering(const ScreenMotionClip &c, const ScreenMotionState &clipTarget,
                            const ScreenMotionState &inherited, Framing inheritedFraming,
                            double time, const MotionStyle &motion,
                            std::optional<ScreenAnchorViewport> v) {
    const auto &t = c.timing;
    const bool isSlowPush = c.paceMode == MotionPaceMode::slowPush;
    const double lead = isSlowPush ? t.duration : std::min(t.leadInDuration, t.duration);
    if (lead <= .0001)
        return layout(clipTarget, v, Framing::focus);
    const double local = std::clamp((time - t.startTime) / lead, 0.0, 1.0);
    const double linear = t.leadInProgressOffset + (1 - t.leadInProgressOffset) * local;
    const double progress = isSlowPush
                                ? ZoomBezierCurve(.28, .08, .72, .92).value(linear)
                                : zoomEasedProgress(linear, t.easing, t.customCurve, motion);
    return interpolate(inherited, clipTarget, progress, v, inheritedFraming, Framing::focus,
                       inheritedFraming == Framing::focus ? std::optional{inherited.position}
                                                          : std::nullopt,
                       clipTarget.position);
}
} // namespace
ScreenMotionTrack::ScreenMotionTrack(QVector<ScreenMotionClip> clips) : m_clips(std::move(clips)) {
    const auto ordered = [](const auto &a, const auto &b) {
        return a.timing.startTime == b.timing.startTime ? a.id.toUpper() < b.id.toUpper()
                                                        : a.timing.startTime < b.timing.startTime;
    };
    if (!std::is_sorted(m_clips.cbegin(), m_clips.cend(), ordered))
        std::stable_sort(m_clips.begin(), m_clips.end(), ordered);
    m_indexed = std::all_of(m_clips.cbegin(), m_clips.cend(),
                            [](const auto &c) { return valid(c.timing); });
    for (qsizetype i = 1; i < m_clips.size() && m_indexed; ++i) {
        const auto &p = m_clips[i - 1].timing, &n = m_clips[i].timing;
        m_indexed = n.startTime >= p.endTime() - .0001 &&
                    (n.startTime - p.endTime() <= zoomAdjacencyTolerance ||
                     n.startTime >= p.effectEndTime() - .0001);
    }
}
std::optional<qsizetype> ScreenMotionTrack::lastStarted(double time) const {
    const auto upper =
        std::upper_bound(m_clips.cbegin(), m_clips.cend(), time,
                         [](double t, const auto &c) { return t < c.timing.startTime; });
    return upper == m_clips.cbegin() ? std::nullopt
                                     : std::optional<qsizetype>{upper - m_clips.cbegin() - 1};
}
bool ScreenMotionTrack::touchesNext(qsizetype i) const {
    return i + 1 < m_clips.size() &&
           std::abs(m_clips[i + 1].timing.startTime - m_clips[i].timing.endTime()) <=
               zoomAdjacencyTolerance;
}
std::optional<ScreenMotionClip> ScreenMotionTrack::activeClip(double time) const {
    if (!std::isfinite(time))
        return std::nullopt;
    const auto i = lastStarted(time);
    if (!i)
        return std::nullopt;
    const auto &c = m_clips[*i];
    return c.timing.returnDuration > 0 && time >= c.timing.effectEndTime() ? std::nullopt
                                                                           : std::optional{c};
}
std::optional<ScreenMotionClip>
ScreenMotionTrack::adjacentPrevious(const ScreenMotionClip &clip) const {
    for (qsizetype i = 1; i < m_clips.size(); ++i) {
        if (m_clips[i].id == clip.id) {
            const auto &prev = m_clips[i - 1];
            return std::abs(prev.timing.endTime() - clip.timing.startTime) <= zoomAdjacencyTolerance
                       ? std::optional{prev}
                       : std::nullopt;
        }
    }
    return std::nullopt;
}
std::optional<ScreenMotionSample>
ScreenMotionTrack::returnFalloff(qsizetype i, const ScreenMotionState &base, double time,
                                 const MotionStyle &motion,
                                 std::optional<ScreenAnchorViewport> v,
                                 std::optional<CompositionPoint> automaticFocus) const {
    const auto &c = m_clips[i];
    const auto &t = c.timing;
    if (t.returnDuration <= .0001 || touchesNext(i) || !(time <= t.effectEndTime()))
        return std::nullopt;
    const auto clipTarget = c.resolvedTarget(automaticFocus);
    const double local = std::clamp((time - t.endTime()) / t.returnDuration, 0.0, 1.0);
    const double linear = t.returnProgressOffset + (1 - t.returnProgressOffset) * local;
    return interpolate(clipTarget, base, zoomEasedProgress(linear, t.easing, t.customCurve, motion),
                       v, Framing::focus, Framing::placement, std::nullopt, clipTarget.position);
}
ScreenMotionSample
ScreenMotionTrack::sampleLayout(double time, const ScreenMotionState &base,
                                const MotionStyle &motion, std::optional<ScreenAnchorViewport> v,
                                std::optional<CompositionPoint> automaticFocus,
                                std::optional<CompositionPoint> inheritedAutomaticFocus) const {
    if (!m_indexed || !std::isfinite(time))
        return scanningSample(time, base, motion, v, automaticFocus, inheritedAutomaticFocus);
    const auto i = lastStarted(time);
    if (!i)
        return layout(base, v, Framing::placement);
    const auto &c = m_clips[*i];
    const auto clipTarget = c.resolvedTarget(automaticFocus);
    if (time < c.timing.endTime()) {
        auto inherited = base;
        auto framing = Framing::placement;
        if (*i > 0) {
            const auto &p = m_clips[*i - 1];
            const bool touches =
                std::abs(p.timing.endTime() - c.timing.startTime) <= zoomAdjacencyTolerance;
            if (touches || p.timing.returnDuration <= .0001) {
                inherited = p.resolvedTarget(touches ? inheritedAutomaticFocus : std::nullopt);
                framing = Framing::focus;
            }
        }
        return entering(c, clipTarget, inherited, framing, time, motion, v);
    }
    if (touchesNext(*i))
        return layout(clipTarget, v, Framing::focus);
    if (auto falling = returnFalloff(*i, base, time, motion, v, automaticFocus))
        return *falling;
    return c.timing.returnDuration > .0001 ? layout(base, v, Framing::placement)
                                           : layout(clipTarget, v, Framing::focus);
}
ScreenMotionSample
ScreenMotionTrack::scanningSample(double time, const ScreenMotionState &base,
                                  const MotionStyle &motion, std::optional<ScreenAnchorViewport> v,
                                  std::optional<CompositionPoint> automaticFocus,
                                  std::optional<CompositionPoint> inheritedAutomaticFocus) const {
    auto inherited = base;
    auto framing = Framing::placement;
    std::optional<qsizetype> previous;
    for (qsizetype i = 0; i < m_clips.size(); ++i) {
        const auto &c = m_clips[i];
        if (!valid(c.timing))
            continue;
        const auto clipTarget = c.resolvedTarget(automaticFocus);
        if (time < c.timing.startTime) {
            if (previous)
                if (auto falling = returnFalloff(*previous, base, time, motion, v, automaticFocus))
                    return *falling;
            return layout(inherited, v, framing);
        }
        if (time < c.timing.endTime())
            return entering(c, clipTarget, inherited, framing, time, motion, v);
        if (!touchesNext(i) && c.timing.returnDuration > .0001) {
            inherited = base;
            framing = Framing::placement;
        } else {
            inherited = c.resolvedTarget(inheritedAutomaticFocus);
            framing = Framing::focus;
        }
        previous = i;
    }
    if (previous) {
        if (auto falling = returnFalloff(*previous, base, time, motion, v, automaticFocus))
            return *falling;
        if (m_clips[*previous].timing.returnDuration > .0001)
            return layout(base, v, Framing::placement);
    }
    return layout(inherited, v, framing);
}

ScreenMotionCreationStyle ScreenMotionCreationStyle::fromClip(const ScreenMotionClip &clip) {
    ScreenMotionCreationStyle s;
    s.target = clip.target;
    s.focusEffect = clip.focusEffect;
    s.origin = clip.origin;
    s.dynamicTilt = clip.dynamicTilt;
    s.paceMode = clip.paceMode;
    s.easing = clip.timing.easing;
    s.customCurve = clip.timing.customCurve;
    s.leadInDuration = clip.timing.requestedLeadInDuration();
    s.returnDuration = clip.timing.requestedReturnDuration();
    return s;
}

bool ScreenMotionCreationStyle::isValid() const {
    const double vals[] = {target.position.x, target.position.y, target.scale,
                           target.rotationX,  target.rotationY,  target.rotationZ,
                           target.perspective, leadInDuration,   returnDuration,
                           customCurve.x1,    customCurve.y1,    customCurve.x2,
                           customCurve.y2};
    for (double v : vals)
        if (!std::isfinite(v))
            return false;
    return target.position.x >= 0.0 && target.position.x <= 1.0 && target.position.y >= 0.0 &&
           target.position.y <= 1.0 && target.scale > 0.0 && target.perspective >= 0.0 &&
           leadInDuration >= 0.0 && leadInDuration <= 5.0 && returnDuration >= 0.0 &&
           returnDuration <= 5.0 && (!focusEffect || focusEffect->isValid());
}

ScreenMotionClip ScreenMotionCreationStyle::makeClip(TransitionTiming timing) const {
    timing.easing = easing;
    timing.customCurve = customCurve;
    timing.preferredLeadInDuration = leadInDuration;
    timing.preferredReturnDuration = returnDuration;
    timing.leadInDuration = std::min(leadInDuration, timing.duration);
    timing.returnDuration = std::min(returnDuration, timing.returnDuration);
    timing.leadInProgressOffset = 0.0;
    timing.returnProgressOffset = 0.0;
    ScreenMotionClip clip;
    clip.timing = timing;
    clip.target = target;
    clip.focusEffect = focusEffect;
    clip.origin = origin;
    clip.dynamicTilt = dynamicTilt;
    clip.paceMode = paceMode;
    return clip;
}

std::optional<ScreenMotionCreationStyle>
ScreenMotionCreationStyle::decode(const QJsonObject &o) {
    static const QStringList kEasings{
        QStringLiteral("线性"), QStringLiteral("二次方缓动"), QStringLiteral("三次方缓动"),
        QStringLiteral("五次平滑"), QStringLiteral("弹簧"), QStringLiteral("自定义曲线")};
    try {
        ScreenMotionCreationStyle s;
        s.target = ScreenMotionState::decode(json::requiredObject(o, "target"));
        if (json::present(o, "focusEffect"))
            s.focusEffect = FocusEffect::decode(json::requiredObject(o, "focusEffect"));
        s.origin = json::enumeration<ZoomOrigin>(o, "origin", {"automatic", "manual"},
                                                 ZoomOrigin::manual);
        s.dynamicTilt = json::boolean(o, "dynamicTilt", false);
        const QString paceStr = json::string(o, "paceMode");
        s.paceMode = (paceStr == QStringLiteral("缓缓推进") || paceStr == QLatin1String("slowPush"))
                         ? MotionPaceMode::slowPush
                         : MotionPaceMode::hold;
        s.easing = json::enumeration<ZoomEasingPreset>(o, "easing", kEasings,
                                                       ZoomEasingPreset::cubic);
        if (json::present(o, "customCurve")) {
            const auto c = json::requiredObject(o, "customCurve");
            s.customCurve = ZoomBezierCurve(json::number(c, "x1", 0.65), json::number(c, "y1", 0.0),
                                            json::number(c, "x2", 0.35), json::number(c, "y2", 1.0));
        }
        s.leadInDuration = json::number(o, "leadInDuration", 0.7);
        s.returnDuration = json::number(o, "returnDuration", 0.7);
        return s.isValid() ? std::optional(s) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

QJsonObject ScreenMotionCreationStyle::encode() const {
    static const QStringList kEasings{
        QStringLiteral("线性"), QStringLiteral("二次方缓动"), QStringLiteral("三次方缓动"),
        QStringLiteral("五次平滑"), QStringLiteral("弹簧"), QStringLiteral("自定义曲线")};
    QJsonObject o{
        {"target", target.encode()},
        {"easing", kEasings.value(int(easing), kEasings[2])},
        {"customCurve", QJsonObject{{"x1", customCurve.x1},
                                    {"y1", customCurve.y1},
                                    {"x2", customCurve.x2},
                                    {"y2", customCurve.y2}}},
        {"leadInDuration", leadInDuration},
        {"returnDuration", returnDuration},
    };
    if (focusEffect)
        o.insert("focusEffect", focusEffect->encode());
    if (origin == ZoomOrigin::automatic)
        o.insert("origin", QStringLiteral("automatic"));
    if (dynamicTilt)
        o.insert("dynamicTilt", true);
    if (paceMode == MotionPaceMode::slowPush)
        o.insert("paceMode", QStringLiteral("缓缓推进"));
    return o;
}
} // namespace dogsc
