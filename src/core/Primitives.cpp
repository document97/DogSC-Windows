#include "Primitives.h"
#include <algorithm>
#include <cmath>
namespace dogsc {
std::optional<HexColor> HexColor::parse(const QString &source) {
    QString digits = source.trimmed();
    if (digits.startsWith('#'))
        digits.remove(0, 1);
    if (digits.size() != 6)
        return std::nullopt;
    quint32 value = 0;
    for (QChar c : digits) {
        const auto n = c.unicode();
        int digit = -1;
        if (n >= '0' && n <= '9')
            digit = n - '0';
        else if (n >= 'a' && n <= 'f')
            digit = n - 'a' + 10;
        else if (n >= 'A' && n <= 'F')
            digit = n - 'A' + 10;
        if (digit < 0)
            return std::nullopt;
        value = (value << 4) | digit;
    }
    return HexColor{value};
}
QString HexColor::hexString() const {
    return '#' + QString::number(rgb24, 16).rightJustified(6, '0').toUpper();
}
std::optional<MediaTimeRange> MediaTimeRange::create(double start, double duration) {
    if (!std::isfinite(start) || !std::isfinite(duration) || duration <= 0 ||
        !std::isfinite(start + duration))
        return std::nullopt;
    return MediaTimeRange{start, duration};
}
std::optional<int> MediaTimeRange::bucketIndex(double timestamp, int count) const {
    if (count <= 0 || !std::isfinite(timestamp) || timestamp < start || timestamp >= end())
        return std::nullopt;
    return std::clamp(static_cast<int>((timestamp - start) / duration * count), 0, count - 1);
}
ZoomBezierCurve::ZoomBezierCurve(double a, double b, double c, double d)
    : x1(std::clamp(a, 0.0, 1.0)), y1(std::clamp(b, 0.0, 1.0)), x2(std::clamp(c, 0.0, 1.0)),
      y2(std::clamp(d, 0.0, 1.0)) {}
CompositionPoint ZoomBezierCurve::point(double parameter) const {
    const double t = std::clamp(parameter, 0.0, 1.0), inv = 1 - t;
    return {3 * inv * inv * t * x1 + 3 * inv * t * t * x2 + t * t * t,
            3 * inv * inv * t * y1 + 3 * inv * t * t * y2 + t * t * t};
}
double ZoomBezierCurve::value(double time) const {
    const double target = std::clamp(time, 0.0, 1.0);
    if (target <= 0 || target >= 1)
        return target;
    double parameter = target;
    for (int i = 0; i < 7; ++i) {
        const auto p = point(parameter);
        const double error = p.x - target;
        if (std::abs(error) < .00001)
            return p.y;
        const double t = std::clamp(parameter, 0.0, 1.0), inv = 1 - t;
        const double derivative =
            3 * inv * inv * x1 + 6 * inv * t * (x2 - x1) + 3 * t * t * (1 - x2);
        if (std::abs(derivative) < .00001)
            break;
        const double next = parameter - error / derivative;
        if (next < 0 || next > 1)
            break;
        parameter = next;
    }
    double lower = 0, upper = 1;
    parameter = target;
    for (int i = 0; i < 18; ++i) {
        const auto p = point(parameter);
        if (std::abs(p.x - target) < .00001)
            return p.y;
        if (p.x < target)
            lower = parameter;
        else
            upper = parameter;
        parameter = (lower + upper) / 2;
    }
    return point(parameter).y;
}
double elementMotionProgress(double linear, ElementMotionCurve curve) {
    const double x = std::clamp(std::isfinite(linear) ? linear : 0, 0.0, 1.0);
    switch (curve) {
    case ElementMotionCurve::smooth:
        return x * x * x * (x * (x * 6 - 15) + 10);
    case ElementMotionCurve::swift:
        return 1 - std::pow(1 - x, 4);
    case ElementMotionCurve::gentle:
        return 1 - std::pow(1 - x, 3);
    }
    return x;
}
QVector<PointerEvent> alignPointerTimeline(QVector<PointerEvent> events, double offset,
                                           double start) {
    events.erase(std::remove_if(events.begin(), events.end(),
                                [](const auto &e) { return !std::isfinite(e.time); }),
                 events.end());
    std::stable_sort(events.begin(), events.end(),
                     [](const auto &a, const auto &b) { return a.time < b.time; });
    const double shift = std::max(offset, 0.0) - std::max(start, 0.0);
    if (shift == 0)
        return events;
    std::optional<PointerEvent> preRoll;
    QVector<PointerEvent> aligned;
    auto seed = [&] {
        auto event = *preRoll;
        event.time = 0;
        event.kind = "move";
        aligned.push_back(event);
    };
    for (auto event : events) {
        const double time = event.time + shift;
        if (time < 0) {
            preRoll = event;
            continue;
        }
        if (aligned.isEmpty() && preRoll && time > .000001)
            seed();
        event.time = std::max(time, 0.0);
        aligned.push_back(event);
    }
    if (aligned.isEmpty() && preRoll)
        seed();
    return aligned;
}
double customAspectRatio(double width, double height) {
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0)
        return 16.0 / 9;
    return std::clamp(width / height, 0.1, 10.0);
}
qint64 exportVideoBitrate(int width, int height, int fps) {
    const qint64 pixels = std::max(qint64(width) * height, qint64(1));
    const qint64 ceiling = pixels >= 7000000 ? 130000000 : pixels >= 3500000 ? 100000000 : 65000000;
    return std::clamp(pixels * std::max(fps, 1) / 6, qint64(12000000), ceiling);
}
double EditorWorkspaceLayout::compression() const {
    const double window = std::max((1440 - size.width()) / 360, (820 - size.height()) / 220);
    const double screen = screenSize ? std::max((2048 - screenSize->width()) / 640,
                                                (1200 - screenSize->height()) / 260)
                                     : 0;
    return std::clamp(std::max(window, screen), 0.0, 1.0);
}
double EditorWorkspaceLayout::value(double regular, double compact) const {
    return regular + (compact - regular) * compression();
}
double EditorWorkspaceLayout::timelineHeight(std::optional<double> preferred,
                                             double availableHeight) const {
    const double surrounding = timelineGap() + outerInset(),
                 budget = std::max(availableHeight - value(320, 260) - surrounding, 170.0);
    const double compactBudget = std::max(std::min(budget, availableHeight * .44), 170.0);
    return std::min(std::ceil(preferred.value_or(value(300, 228))), value(budget, compactBudget));
}
} // namespace dogsc
