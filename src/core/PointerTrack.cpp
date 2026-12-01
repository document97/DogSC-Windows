#include "PointerTrack.h"
#include <cmath>
#include <limits>
#include <numbers>
namespace dogsc {
namespace {
constexpr double tiny = std::numeric_limits<double>::denorm_min();
double unit(double v) {
    return std::clamp(v, 0.0, 1.0);
}
QPointF clamp(QPointF p) {
    return {unit(p.x()), unit(p.y())};
}
QPointF lerp(QPointF a, QPointF b, double progress) {
    return a + (b - a) * progress;
}
bool click(const PointerEvent &e) {
    return e.kind == "leftClick" || e.kind == "rightClick";
}
double smoother(double t) {
    t = unit(t);
    return t * t * t * (t * (t * 6 - 15) + 10);
}
} // namespace
PointerTrack::PointerTrack(QVector<PointerEvent> events)
    : m_events(std::move(events)),
      m_cache(std::make_shared<BoundedCache<SpringKey, QVector<SpringSample>>>(2)) {
    m_events.erase(std::remove_if(m_events.begin(), m_events.end(),
                                  [](const auto &e) { return !std::isfinite(e.time); }),
                   m_events.end());
    std::stable_sort(m_events.begin(), m_events.end(),
                     [](const auto &a, const auto &b) { return a.time < b.time; });
}
qsizetype PointerTrack::firstIndex(double time, bool inclusive) const {
    if (inclusive)
        return std::lower_bound(m_events.begin(), m_events.end(), time,
                                [](const auto &e, double t) { return e.time < t; }) -
               m_events.begin();
    return std::upper_bound(m_events.begin(), m_events.end(), time,
                            [](double t, const auto &e) { return t < e.time; }) -
           m_events.begin();
}
bool PointerTrack::continuous(const PointerEvent &a, const PointerEvent &b) {
    const double duration = b.time - a.time;
    if (duration <= 0)
        return false;
    if (duration <= .12)
        return true;
    if (duration > .5)
        return false;
    const auto delta = b.location - a.location;
    return QPointF::dotProduct(delta, delta) <= .03 * .03;
}
QPointF PointerTrack::tangent(qsizetype index) const {
    const auto &current = m_events[index];
    qsizetype previous = index - 1, next = index + 1;
    while (previous >= 0 && m_events[previous].time >= current.time)
        --previous;
    while (next < m_events.size() && m_events[next].time <= current.time)
        ++next;
    if (previous >= 0 && next < m_events.size()) {
        const auto &a = m_events[previous];
        const auto &b = m_events[next];
        const double before = current.time - a.time, after = b.time - current.time;
        if (before <= 0 || after <= 0)
            return {};
        auto axis = [&](double av, double value, double bv) {
            const double s1 = (value - av) / before, s2 = (bv - value) / after;
            if (!std::isfinite(s1) || !std::isfinite(s2) || s1 * s2 <= 0)
                return 0.0;
            const double w1 = 2 * after + before, w2 = after + 2 * before,
                         denominator = w1 / s1 + w2 / s2;
            if (!std::isfinite(denominator) || std::abs(denominator) <= tiny)
                return 0.0;
            return (w1 + w2) / denominator;
        };
        return {axis(a.location.x(), current.location.x(), b.location.x()),
                axis(a.location.y(), current.location.y(), b.location.y())};
    }
    if (next < m_events.size()) {
        const double duration = m_events[next].time - current.time;
        return duration > 0 ? (m_events[next].location - current.location) / duration : QPointF{};
    }
    if (previous >= 0) {
        const double duration = current.time - m_events[previous].time;
        return duration > 0 ? (current.location - m_events[previous].location) / duration
                            : QPointF{};
    }
    return {};
}
QPointF PointerTrack::interpolatedLocation(qsizetype lowerIndex, qsizetype upperIndex, double time,
                                           const MotionStyle &motion) const {
    const auto &lower = m_events[lowerIndex];
    const auto &upper = m_events[upperIndex];
    const double duration = upper.time - lower.time;
    if (duration <= 0 || !continuous(lower, upper))
        return lower.location;
    const double progress = unit((time - lower.time) / duration);
    if (motion.cursor == CursorMotionStyle::none)
        return lerp(lower.location, upper.location, progress);
    double scale = 1;
    if (motion.cursor == CursorMotionStyle::medium)
        scale = .78;
    else if (motion.cursor == CursorMotionStyle::smooth) {
        const double mass = std::max(motion.cursorSpringMass, .01),
                     stiffness = std::max(motion.cursorSpringStiffness, .01),
                     damping = std::max(motion.cursorSpringDamping, .01);
        const double frequency = std::sqrt(stiffness / mass), decay = damping / (2 * mass);
        scale = std::clamp(.25 + 1.1 * frequency / (frequency + decay), .25, 1.2);
    }
    const double t2 = progress * progress, t3 = t2 * progress, h00 = 2 * t3 - 3 * t2 + 1,
                 h10 = t3 - 2 * t2 + progress, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
    return clamp(lower.location * h00 + tangent(lowerIndex) * (h10 * duration * scale) +
                 upper.location * h01 + tangent(upperIndex) * (h11 * duration * scale));
}
std::optional<QPointF> PointerTrack::resolvedLocation(double time,
                                                      const MotionStyle &motion) const {
    if (m_events.isEmpty() || !(time >= m_events.front().time))
        return std::nullopt;
    const auto upper = firstIndex(time, false), lower = std::max(upper - 1, qsizetype(0));
    if (motion.cursor == CursorMotionStyle::smooth)
        return springLocation(time, motion).value_or(m_events[lower].location);
    if (upper < m_events.size() && m_events[upper].time > m_events[lower].time)
        return interpolatedLocation(lower, upper, time, motion);
    return m_events[lower].location;
}
void PointerTrack::prewarmCursorSpring(const MotionStyle &motion,
                                       const std::function<bool()> &cancelled) const {
    if (motion.cursor != CursorMotionStyle::smooth || m_events.isEmpty())
        return;
    m_cache->valueIfBuilt(SpringKey{motion.cursorSpringMass, motion.cursorSpringStiffness,
                                    motion.cursorSpringDamping},
                          [&] { return makeSpringSamples(motion, cancelled); });
}
std::optional<QPointF> PointerTrack::springLocation(double time, const MotionStyle &motion) const {
    const auto samples =
        m_cache->value(SpringKey{motion.cursorSpringMass, motion.cursorSpringStiffness,
                                 motion.cursorSpringDamping},
                       [&] {
                           return makeSpringSamples(motion, [] { return false; })
                               .value_or(QVector<SpringSample>{});
                       });
    if (samples.isEmpty())
        return std::nullopt;
    if (time <= samples.front().time)
        return samples.front().location;
    if (time >= samples.back().time)
        return samples.back().location;
    auto upper = std::upper_bound(samples.begin(), samples.end(), time,
                                  [](double t, const auto &s) { return t < s.time; });
    const auto &b = *upper;
    const auto &a = *(upper - 1);
    return lerp(a.location, b.location, unit((time - a.time) / std::max(b.time - a.time, tiny)));
}
std::optional<QVector<PointerTrack::SpringSample>>
PointerTrack::makeSpringSamples(const MotionStyle &motion,
                                const std::function<bool()> &cancelled) const {
    if (m_events.isEmpty())
        return QVector<SpringSample>{};
    const auto &first = m_events.front();
    const auto &last = m_events.back();
    const double interval = 1.0 / 240, mass = std::max(motion.cursorSpringMass, .01),
                 stiffness = std::max(motion.cursorSpringStiffness, .01),
                 damping = std::max(motion.cursorSpringDamping, .01);
    const double endTime =
        std::max(last.time, first.time) + std::max(.65, 6 * std::sqrt(mass / stiffness));
    QPointF position = first.location, velocity, stableTarget = first.location;
    qsizetype eventIndex = 1;
    double sampleTime = first.time;
    quint64 iteration = 0;
    QVector<SpringSample> samples{{sampleTime, position}};
    samples.reserve(std::max(qsizetype((endTime - first.time) / interval) + 2, qsizetype(1)));
    while (sampleTime < endTime) {
        if ((iteration & 1023) == 0 && cancelled())
            return std::nullopt;
        const double nextTime = std::min(sampleTime + interval, endTime);
        while (eventIndex < m_events.size() && m_events[eventIndex].time <= nextTime)
            ++eventIndex;
        const auto lowerIndex = std::max(eventIndex - 1, qsizetype(0));
        QPointF target = last.location;
        if (eventIndex < m_events.size()) {
            const auto &lower = m_events[lowerIndex];
            const auto &upper = m_events[eventIndex];
            const double duration = std::max(upper.time - lower.time, tiny);
            target = continuous(lower, upper) ? lerp(lower.location, upper.location,
                                                     unit((nextTime - lower.time) / duration))
                                              : lower.location;
        }
        const auto delta = target - stableTarget;
        if (QPointF::dotProduct(delta, delta) >= .00035 * .00035)
            stableTarget = target;
        const double dt = std::max(nextTime - sampleTime, 0.0);
        const auto acceleration =
            ((stableTarget - position) * stiffness - velocity * damping) / mass;
        velocity += acceleration * dt;
        position = clamp(position + velocity * dt);
        sampleTime = nextTime;
        samples.push_back({sampleTime, position});
        ++iteration;
    }
    return anchorClicks(samples, cancelled);
}
std::optional<QVector<PointerTrack::SpringSample>>
PointerTrack::anchorClicks(const QVector<SpringSample> &base,
                           const std::function<bool()> &cancelled) const {
    QVector<PointerEvent> clicks;
    for (const auto &e : m_events)
        if (click(e))
            clicks.push_back(e);
    if (base.isEmpty() || clicks.isEmpty())
        return base;
    QVector<SpringSample> samples;
    samples.reserve(base.size() + clicks.size());
    qsizetype baseIndex = 0;
    if (base.size() <= 1)
        samples = base;
    else {
        for (qsizetype i = 0; i < clicks.size(); ++i) {
            if ((i & 255) == 0 && cancelled())
                return std::nullopt;
            const auto &click = clicks[i];
            if (click.time < base.front().time || click.time > base.back().time)
                continue;
            while (baseIndex < base.size() && base[baseIndex].time < click.time - 1e-7)
                samples.push_back(base[baseIndex++]);
            if (baseIndex < base.size() && std::abs(base[baseIndex].time - click.time) <= 1e-7) {
                if (samples.isEmpty() || samples.back().time != base[baseIndex].time)
                    samples.push_back(base[baseIndex]);
                ++baseIndex;
                continue;
            }
            if (samples.isEmpty() || baseIndex >= base.size())
                continue;
            const auto &before = samples.back();
            if (std::abs(before.time - click.time) <= 1e-7)
                continue;
            const auto &after = base[baseIndex];
            samples.push_back({click.time, lerp(before.location, after.location,
                                                unit((click.time - before.time) /
                                                     std::max(after.time - before.time, tiny)))});
        }
        for (; baseIndex < base.size(); ++baseIndex)
            samples.push_back(base[baseIndex]);
    }
    for (qsizetype i = 0; i < clicks.size(); ++i) {
        if (cancelled())
            return std::nullopt;
        const auto &click = clicks[i];
        auto anchor = std::lower_bound(samples.begin(), samples.end(), click.time,
                                       [](const auto &s, double t) { return s.time < t; });
        if (anchor == samples.end() || std::abs(anchor->time - click.time) > 1e-7)
            continue;
        const double start = std::max({samples.front().time, click.time - .18,
                                       i > 0 ? (clicks[i - 1].time + click.time) * .5
                                             : -std::numeric_limits<double>::infinity()});
        const double end =
            std::min({samples.back().time, click.time + .18,
                      i + 1 < clicks.size() ? (click.time + clicks[i + 1].time) * .5
                                            : std::numeric_limits<double>::infinity()});
        const auto correction = click.location - anchor->location;
        auto lower = std::lower_bound(samples.begin(), samples.end(), start,
                                      [](const auto &s, double t) { return s.time < t; });
        auto upper = std::upper_bound(samples.begin(), samples.end(), end,
                                      [](double t, const auto &s) { return t < s.time; });
        for (auto it = lower; it != upper; ++it) {
            const double span = it->time <= click.time ? click.time - start : end - click.time;
            const double progress = span > 0
                                        ? (it->time <= click.time ? (it->time - start) / span
                                                                  : (it->time - click.time) / span)
                                        : 1;
            const double weight =
                it->time <= click.time ? smoother(progress) : 1 - smoother(progress);
            it->location = clamp(it->location + correction * weight);
        }
        *anchor = {click.time, click.location};
    }
    return samples;
}
double PointerTrack::rotation(double time, QPointF location, const MotionStyle &motion,
                              double strength) const {
    const double bounded = std::clamp(strength, 2.0, 4.0);
    double window = .08, degrees = 9, weight = .38, span = .18;
    switch (motion.cursor) {
    case CursorMotionStyle::smooth:
        window = .08;
        degrees = 9;
        weight = .38;
        span = .18;
        break;
    case CursorMotionStyle::medium:
        window = .065;
        degrees = 8;
        weight = .24;
        span = .22;
        break;
    case CursorMotionStyle::rapid:
        window = .05;
        degrees = 7;
        weight = .12;
        span = .28;
        break;
    case CursorMotionStyle::none:
        return 0;
    }
    const auto previous = resolvedLocation(time - window, motion),
               older = resolvedLocation(time - window * 2, motion);
    if (!previous || !older)
        return 0;
    const auto velocity =
        (location - *previous) / window * (1 - weight) + (*previous - *older) / window * weight;
    const double speed = std::hypot(velocity.x(), velocity.y()), gain = std::max(bounded, .25),
                 threshold = .006 / gain;
    if (!std::isfinite(speed) || speed <= threshold)
        return 0;
    const double torque = std::clamp((velocity.x() - velocity.y()) / std::max(speed, 1e-6) /
                                         std::sqrt(2.0),
                                     -1.0, 1.0),
                 response = unit((speed - threshold) / (span / gain));
    const auto lower = std::max(firstIndex(time, false) - 1, qsizetype(0));
    const double elapsed = std::max(time - m_events[lower].time, 0.0),
                 idle = unit(1 - elapsed / .18);
    return -degrees * (.35 + .65 * bounded) * response * response * (3 - 2 * response) * torque *
           idle * std::numbers::pi / 180;
}
PointerTrackEvaluation PointerTrack::evaluation(double time, const MotionStyle &motion,
                                                const CursorStyle &style) const {
    const auto location = resolvedLocation(time, motion);
    if (!location)
        return {};
    const auto lower = std::max(firstIndex(time, false) - 1, qsizetype(0));
    const auto &event = m_events[lower];
    if (style.assetId == "system.hidden" ||
        (style.hideWhenIdle && time - event.time > style.idleDelay))
        return {location, std::nullopt};
    std::optional<PointerClickPhase> phase;
    const double duration = style.clickEffectDuration();
    if (duration > 0) {
        std::optional<PointerEvent> latest;
        const auto start = firstIndex(time - duration, true);
        for (auto i = start; i < m_events.size() && m_events[i].time <= time; ++i)
            if (click(m_events[i]))
                latest = m_events[i];
        if (latest) {
            const double elapsed = std::max(time - latest->time, 0.0);
            phase = PointerClickPhase{unit(elapsed / duration), elapsed, duration, latest->kind};
        }
    }
    const double angle = rotation(time, *location, motion, style.motionTiltStrength);
    return {location, PointerSample{*location, phase.has_value(), phase,
                                    std::isfinite(angle) ? angle : 0, event.cursorAsset}};
}
std::optional<QPointF> PointerTrack::samplePosition(double time, const MotionStyle &motion) const {
    return evaluation(time, motion, {}).position;
}
QVector<PointerEvent> PointerTrack::eventsInRange(double start, double end) const {
    if (!std::isfinite(start) || !std::isfinite(end) || end < start)
        return {};
    const auto lower = firstIndex(start, true), upper = firstIndex(end, false);
    return m_events.mid(lower, upper - lower);
}
} // namespace dogsc
