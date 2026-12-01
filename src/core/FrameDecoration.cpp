#include "FrameDecoration.h"
#include <QTextBoundaryFinder>
namespace dogsc {
namespace {
QString prefix(const QString &text, int limit) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    int end = 0;
    for (int i = 0; i < limit; ++i) {
        const int next = finder.toNextBoundary();
        if (next < 0)
            return text;
        end = next;
    }
    return text.left(end);
}
} // namespace
double overlayEffectProgress(const OverlayTiming &t, MosaicTransitionStyle style, double enter,
                             double exit, double time) {
    if (!(t.duration > 0))
        return 0;
    if (style == MosaicTransitionStyle::none)
        return 1;
    const double elapsed = std::max(time - t.startTime, 0.0),
                 remaining = std::max(t.endTime() - time, 0.0);
    double a = enter > 0 ? std::clamp(elapsed / enter, 0.0, 1.0) : 1,
           b = exit > 0 ? std::clamp(remaining / exit, 0.0, 1.0) : 1;
    if (style == MosaicTransitionStyle::smooth) {
        a = elementMotionProgress(a, ElementMotionCurve::smooth);
        b = elementMotionProgress(b, ElementMotionCurve::smooth);
    }
    return std::min(a, b);
}
std::optional<FrameScreenChromeScene> evaluateScreenDecoration(const CanvasStyle &s,
                                                               const ScreenSceneEvaluation &g,
                                                               double styleScale,
                                                               double groupScale) {
    const auto style = s.screenFrame;
    if (style == ScreenFrameStyle::none)
        return std::nullopt;
    const double authoredScale = std::clamp(s.screenFrameScale, .6, 1.6),
                 motionScale = std::max(g.manualScale * g.viewport.scale * groupScale, .0001),
                 scale = std::max(styleScale * motionScale * authoredScale, .0001);
    const auto insets =
        decorationInsetsAtScaleOne(style, s.screenFrameScale, s.screenFrameToolbarScale,
                                   g.fittedRect.width, g.fittedRect.height, styleScale);
    const double top = insets.top * motionScale, right = insets.right * motionScale,
                 bottom = insets.bottom * motionScale, left = insets.left * motionScale;
    const CompositionRect outer{g.finalRect.x - left, g.finalRect.y - top,
                                g.finalRect.width + left + right,
                                g.finalRect.height + top + bottom};
    const CompositionRect toolbar{outer.x, outer.y, outer.width,
                                  top + std::min(2 * scale, top * .08)};
    FrameScreenChromeKind kind = FrameScreenChromeKind::window;
    switch (style) {
    case ScreenFrameStyle::browserLight:
    case ScreenFrameStyle::browserDark:
        kind = FrameScreenChromeKind::browser;
        break;
    case ScreenFrameStyle::devicePhone:
        kind = g.finalRect.width >= g.finalRect.height ? FrameScreenChromeKind::devicePhoneLandscape
                                                       : FrameScreenChromeKind::devicePhonePortrait;
        break;
    case ScreenFrameStyle::deviceTablet:
        kind = g.finalRect.width >= g.finalRect.height
                   ? FrameScreenChromeKind::deviceTabletLandscape
                   : FrameScreenChromeKind::deviceTabletPortrait;
        break;
    case ScreenFrameStyle::devicePhonePortrait:
        kind = FrameScreenChromeKind::devicePhonePortrait;
        break;
    case ScreenFrameStyle::devicePhoneLandscape:
        kind = FrameScreenChromeKind::devicePhoneLandscape;
        break;
    case ScreenFrameStyle::deviceTabletPortrait:
        kind = FrameScreenChromeKind::deviceTabletPortrait;
        break;
    case ScreenFrameStyle::deviceTabletLandscape:
        kind = FrameScreenChromeKind::deviceTabletLandscape;
        break;
    default:
        break;
    }
    const bool device =
                   kind != FrameScreenChromeKind::window && kind != FrameScreenChromeKind::browser,
               phone = kind == FrameScreenChromeKind::devicePhonePortrait ||
                       kind == FrameScreenChromeKind::devicePhoneLandscape,
               dark = style == ScreenFrameStyle::windowDark ||
                      style == ScreenFrameStyle::browserDark || device;
    const auto defaults = screenFrameDefaults(style);
    const double authoredOuter =
                     std::clamp(s.screenFrameOuterCornerRadius.value_or(
                                    device ? std::min(outer.width, outer.height) *
                                                 (phone ? .11 : .065) / std::max(scale, .0001)
                                           : defaults.outerRadius),
                                0.0, 160.0),
                 outerRadius =
                     std::min(authoredOuter * scale, std::min(outer.width, outer.height) / 2),
                 authoredContent =
                     std::clamp(s.screenFrameContentCornerRadius.value_or(
                                    device ? std::max(outerRadius - std::min(top, left), 0.0) /
                                                 std::max(scale, .0001)
                                           : defaults.contentRadius),
                                0.0, 160.0),
                 contentRadius = std::min(authoredContent * scale,
                                          std::min(g.finalRect.width, g.finalRect.height) / 2);
    return FrameScreenChromeScene{kind,
                                  outer,
                                  toolbar,
                                  g.finalRect,
                                  outerRadius,
                                  contentRadius,
                                  HexColor{dark ? 0x222327u : 0xecedf0u},
                                  HexColor{dark ? 0x313238u : 0xf4f4f6u},
                                  HexColor{dark ? 0x4b4d55u : 0xc9caceu},
                                  HexColor{dark ? 0x1b1c20u : 0xffffffu},
                                  HexColor{dark ? 0xa9abb3u : 0x7a7c84u},
                                  prefix(s.screenFrameTitle, 120),
                                  prefix(s.screenFrameBrowserAddress, 240)};
}
} // namespace dogsc
