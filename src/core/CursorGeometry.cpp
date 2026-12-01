#include "CursorGeometry.h"
#include <cmath>
#include <numbers>
namespace dogsc {
std::optional<CursorRenderLayout> cursorLayout(CompositionPoint p, double edge, double styleSize,
                                               const CursorAssetMetrics &m) {
    for (double value : {p.x, p.y, edge, m.hotspot.x, m.hotspot.y, m.intrinsicSize.width(),
                         m.intrinsicSize.height(), m.scaleReferenceHeight})
        if (!std::isfinite(value))
            return std::nullopt;
    if (edge <= 0 || m.intrinsicSize.width() <= 0 || m.intrinsicSize.height() <= 0 ||
        m.scaleReferenceHeight <= 0)
        return std::nullopt;
    const double multiplier = std::clamp(styleSize, .25, 6.0),
                 reference = std::max(edge * 44 / 1080 * multiplier, 1.0),
                 scale = reference / m.scaleReferenceHeight, w = m.intrinsicSize.width() * scale,
                 h = m.intrinsicSize.height() * scale;
    const auto hotspot =
        CompositionPoint{std::clamp(m.hotspot.x, 0.0, 1.0), std::clamp(m.hotspot.y, 0.0, 1.0)};
    return CursorRenderLayout{
        {p.x - w * hotspot.x, p.y - h * hotspot.y}, {w, h},   p, reference * 1.45,
        std::max(reference * .08, edge * 2 / 1080), reference};
}
std::optional<CursorClickGeometryFrame> cursorClickGeometry(CursorClickEffectStyle style, double p,
                                                            double base, double opacity,
                                                            double scale) {
    if (style == CursorClickEffectStyle::none || !(p >= 0 && p <= 1) || !(base > 0))
        return std::nullopt;
    const double h = base * std::clamp(scale, .4, 3.0), o = std::clamp(opacity, .05, 1.0);
    CursorClickGeometryFrame f;
    f.style = style;
    f.progress = p;
    switch (style) {
    case CursorClickEffectStyle::ripple: {
        const double e = 1 - std::pow(1 - p, 3);
        f.primaryDiameter = h * (.45 + 1.45 * e);
        f.primaryLineWidth = std::max(h * (.075 - .04 * p), 1.2);
        f.primaryOpacity = std::max(o * .95 * (1 - std::pow(p, 1.3)), 0.0);
        f.primaryGlowRadius = h * .10 * (1 - p);
        if (p < .35) {
            const double dot = p / .35;
            f.secondaryDiameter = h * .28 * (1 - dot);
            f.secondaryOpacity = std::max(o * .85 * (1 - dot), 0.0);
            f.secondaryIsFilled = true;
            f.secondaryGlowRadius = h * .08 * (1 - dot);
        }
        f.maxFootprintDiameter = h * 2.2;
        break;
    }
    case CursorClickEffectStyle::glow: {
        if (p < .18) {
            const double bloom = p / .18;
            f.primaryDiameter = h * (.75 + .50 * (1 - std::pow(1 - bloom, 2)));
            f.primaryOpacity = std::max(o * .78 * bloom, 0.0);
        } else {
            const double fade = (p - .18) / .82;
            f.primaryDiameter = h * (1.25 + .55 * fade);
            f.primaryOpacity = std::max(o * .78 * (1 - std::pow(fade, 1.4)), 0.0);
        }
        f.primaryIsFilled = true;
        f.primaryGlowRadius = h * .30;
        f.secondaryDiameter = f.primaryDiameter * .50;
        f.secondaryOpacity = f.primaryOpacity * .75;
        f.secondaryIsFilled = true;
        f.secondaryGlowRadius = h * .18;
        f.maxFootprintDiameter = h * 2.2;
        break;
    }
    case CursorClickEffectStyle::pulse: {
        const double e = 1 - std::pow(1 - p, 2.5);
        f.primaryDiameter = h * (.50 + 1.25 * e);
        f.primaryLineWidth = std::max(h * .065, 1.2);
        f.primaryOpacity = std::max(o * .90 * (1 - p), 0.0);
        f.primaryGlowRadius = h * .10 * (1 - p);
        if (p <= .55) {
            const double inner = p / .55, innerEase = std::sin(inner * std::numbers::pi);
            f.secondaryDiameter = h * (.25 + .45 * innerEase);
            f.secondaryOpacity = std::max(o * .55 * (1 - inner), 0.0);
            f.secondaryIsFilled = true;
            f.secondaryGlowRadius = h * .12 * (1 - inner);
        }
        f.maxFootprintDiameter = h * 2;
        break;
    }
    case CursorClickEffectStyle::burst: {
        f.primaryDiameter = std::max(h * (.35 - .18 * p), 1.0);
        f.primaryOpacity = std::max(o * .95 * (1 - std::pow(p, 2)), 0.0);
        f.primaryIsFilled = true;
        f.primaryGlowRadius = h * .14 * (1 - p);
        f.secondaryDiameter = h * (.45 + .55 * p);
        f.secondaryLineWidth = std::max(h * .035, 1.0);
        f.secondaryOpacity = std::max(o * .55 * (1 - p), 0.0);
        f.secondaryGlowRadius = h * .08 * (1 - p);
        const double e = 1 - std::pow(1 - p, 2);
        f.accentOffset = h * (.28 + .38 * e);
        f.accentSize = std::max(h * .075 * (1 - p), 1.2);
        f.accentOpacity = std::max(o * .85 * (1 - p), 0.0);
        f.maxFootprintDiameter = h * 1.8;
        break;
    }
    case CursorClickEffectStyle::none:
        return std::nullopt;
    }
    return f;
}
} // namespace dogsc
