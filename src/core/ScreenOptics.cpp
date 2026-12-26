#include "ScreenOptics.h"
#include "JsonContract.h"
#include "RecorderProject.h"
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {
using namespace json;

const QStringList kLensTextures{"crt", "vhs", "fisheye", "film", "macro", "prism"};
const QStringList kEffectScopes{"whole", "shotsOnly"};
const QStringList kPictureLooks{"natural", "vivid", "monochrome"};

double lerp(double a, double b, double t) {
    return a + (b - a) * t;
}

double hermite(double t) {
    const double c = std::clamp(t, 0.0, 1.0);
    return c * c * (3.0 - 2.0 * c);
}

bool finiteIn(double v, double lo, double hi) {
    return std::isfinite(v) && v >= lo && v <= hi;
}
} // namespace

QString lensTextureId(LensTexture texture) {
    return label(texture, kLensTextures);
}

std::optional<LensTexture> parseLensTexture(const QString &id) {
    const auto idx = kLensTextures.indexOf(id);
    if (idx < 0)
        return std::nullopt;
    return static_cast<LensTexture>(idx);
}

QString screenEffectScopeId(ScreenEffectScope scope) {
    return label(scope, kEffectScopes);
}

std::optional<ScreenEffectScope> parseScreenEffectScope(const QString &id) {
    const auto idx = kEffectScopes.indexOf(id);
    if (idx < 0)
        return std::nullopt;
    return static_cast<ScreenEffectScope>(idx);
}

bool RecordingLens::hasScreenEffects() const {
    return depth > 1e-4 || vignette > 1e-4 || (texture.has_value() && textureStrength > 1e-4);
}

bool RecordingLens::isDefault() const {
    return tracksCursor && !motionBlur && std::abs(motionBlurStrength - 0.6) < 1e-6 &&
           !usesDiagonalFocus && depth <= 1e-6 && std::abs(focusDirection) <= 1e-6 &&
           std::abs(focusAngle) <= 1e-6 && vignette <= 1e-6 && !texture.has_value() &&
           std::abs(textureStrength - 0.55) < 1e-6 && std::abs(scanlineStrength - 0.45) < 1e-6 &&
           !effectScope.has_value();
}

ScreenEffectScope RecordingLens::editingScope() const {
    if (effectScope)
        return *effectScope;
    return hasScreenEffects() ? ScreenEffectScope::shotsOnly : ScreenEffectScope::whole;
}

bool RecordingLens::isValid() const {
    return finiteIn(motionBlurStrength, 0.0, 1.0) && finiteIn(depth, 0.0, 1.0) &&
           finiteIn(focusDirection, -1.0, 1.0) && finiteIn(focusAngle, -45.0, 45.0) &&
           finiteIn(vignette, 0.0, 1.0) && finiteIn(textureStrength, 0.0, 1.0) &&
           finiteIn(scanlineStrength, 0.0, 1.0);
}

RecordingLens RecordingLens::clamped() const {
    RecordingLens r = *this;
    auto safe = [](double v, double fb, double lo, double hi) {
        return std::clamp(std::isfinite(v) ? v : fb, lo, hi);
    };
    r.motionBlurStrength = safe(r.motionBlurStrength, 0.6, 0.0, 1.0);
    r.depth = safe(r.depth, 0.0, 0.0, 1.0);
    r.focusDirection = safe(r.focusDirection, 0.0, -1.0, 1.0);
    r.focusAngle = safe(r.focusAngle, 0.0, -45.0, 45.0);
    r.vignette = safe(r.vignette, 0.0, 0.0, 1.0);
    r.textureStrength = safe(r.textureStrength, 0.55, 0.0, 1.0);
    r.scanlineStrength = safe(r.scanlineStrength, 0.45, 0.0, 1.0);
    return r;
}

RecordingLens RecordingLens::blend(const RecordingLens &from, const RecordingLens &to, double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    RecordingLens r = u < 0.5 ? from : to;
    r.motionBlurStrength = lerp(from.motionBlurStrength, to.motionBlurStrength, u);
    r.depth = lerp(from.depth, to.depth, u);
    r.focusDirection = lerp(from.focusDirection, to.focusDirection, u);
    r.focusAngle = lerp(from.focusAngle, to.focusAngle, u);
    r.vignette = lerp(from.vignette, to.vignette, u);
    if (from.texture == to.texture) {
        r.texture = to.texture;
        r.textureStrength = lerp(from.textureStrength, to.textureStrength, u);
        r.scanlineStrength = lerp(from.scanlineStrength, to.scanlineStrength, u);
    } else if (!from.texture && to.texture) {
        r.texture = to.texture;
        r.textureStrength = to.textureStrength * u;
        r.scanlineStrength = to.scanlineStrength * u;
    } else if (from.texture && !to.texture) {
        r.texture = from.texture;
        r.textureStrength = from.textureStrength * (1.0 - u);
        r.scanlineStrength = from.scanlineStrength * (1.0 - u);
    } else {
        r.texture = u < 0.5 ? from.texture : to.texture;
        r.textureStrength =
            u < 0.5 ? from.textureStrength * (1.0 - u * 2.0) : to.textureStrength * ((u - 0.5) * 2.0);
        r.scanlineStrength = u < 0.5 ? from.scanlineStrength : to.scanlineStrength;
    }
    return r;
}

RecordingLens RecordingLens::decode(const QJsonObject &o) {
    RecordingLens r;
    r.tracksCursor = boolean(o, "tracksCursor", true);
    r.motionBlur = boolean(o, "motionBlur", false);
    r.motionBlurStrength = number(o, "motionBlurStrength", 0.6);
    r.usesDiagonalFocus = boolean(o, "usesDiagonalFocus", false);
    r.depth = number(o, "depth", 0.0);
    r.focusDirection = number(o, "focusDirection", 0.0);
    r.focusAngle = number(o, "focusAngle", 0.0);
    r.vignette = number(o, "vignette", 0.0);
    if (present(o, "texture")) {
        const auto parsed = parseLensTexture(requiredString(o, "texture"));
        if (!parsed)
            fail("texture");
        r.texture = *parsed;
    }
    r.textureStrength = number(o, "textureStrength", 0.55);
    r.scanlineStrength = number(o, "scanlineStrength", 0.45);
    if (present(o, "effectScope")) {
        const auto parsed = parseScreenEffectScope(requiredString(o, "effectScope"));
        if (!parsed)
            fail("effectScope");
        r.effectScope = *parsed;
    }
    return r;
}

QJsonObject RecordingLens::encode() const {
    QJsonObject o;
    if (!tracksCursor)
        o["tracksCursor"] = false;
    if (motionBlur)
        o["motionBlur"] = true;
    if (std::abs(motionBlurStrength - 0.6) > 1e-6)
        o["motionBlurStrength"] = motionBlurStrength;
    if (usesDiagonalFocus)
        o["usesDiagonalFocus"] = true;
    if (depth > 1e-6)
        o["depth"] = depth;
    if (std::abs(focusDirection) > 1e-6)
        o["focusDirection"] = focusDirection;
    if (std::abs(focusAngle) > 1e-6)
        o["focusAngle"] = focusAngle;
    if (vignette > 1e-6)
        o["vignette"] = vignette;
    if (texture)
        o["texture"] = lensTextureId(*texture);
    if (std::abs(textureStrength - 0.55) > 1e-6)
        o["textureStrength"] = textureStrength;
    if (std::abs(scanlineStrength - 0.45) > 1e-6)
        o["scanlineStrength"] = scanlineStrength;
    if (effectScope)
        o["effectScope"] = screenEffectScopeId(*effectScope);
    return o;
}

ScreenLook ScreenLook::fromLens(const RecordingLens &raw) {
    const auto l = raw.clamped();
    ScreenLook out;
    out.usesDiagonalFocus = l.usesDiagonalFocus;
    out.depth = l.depth;
    out.focusDirection = l.focusDirection;
    out.focusAngle = l.focusAngle;
    out.vignette = l.vignette;
    out.texture = l.texture;
    out.textureStrength = l.textureStrength;
    out.scanlineStrength = l.scanlineStrength;
    return out;
}

ScreenLook ScreenLook::blend(const ScreenLook &from, const ScreenLook &to, double t,
                             uint32_t components) {
    const double u = std::clamp(t, 0.0, 1.0);
    if (u <= 1e-6 || components == LensComponents::none)
        return from;
    ScreenLook r = from;
    if (components & LensComponents::focus) {
        r.usesDiagonalFocus = u >= 0.5 ? to.usesDiagonalFocus : from.usesDiagonalFocus;
        if (from.depth <= 1e-4 && to.depth > 1e-4)
            r.usesDiagonalFocus = to.usesDiagonalFocus;
        r.depth = lerp(from.depth, to.depth, u);
        r.focusDirection = lerp(from.focusDirection, to.focusDirection, u);
        r.focusAngle = lerp(from.focusAngle, to.focusAngle, u);
    }
    if (components & LensComponents::vignette) {
        r.vignette = lerp(from.vignette, to.vignette, u);
    }
    if (components & LensComponents::texture) {
        if (from.texture == to.texture) {
            r.texture = to.texture;
            r.textureStrength = lerp(from.textureStrength, to.textureStrength, u);
            r.scanlineStrength = lerp(from.scanlineStrength, to.scanlineStrength, u);
        } else if (!from.texture && to.texture) {
            r.texture = to.texture;
            r.textureStrength = to.textureStrength * u;
            r.scanlineStrength = to.scanlineStrength * u;
        } else if (from.texture && !to.texture) {
            r.texture = from.texture;
            r.textureStrength = from.textureStrength * (1.0 - u);
            r.scanlineStrength = from.scanlineStrength * (1.0 - u);
        } else {
            r.texture = u < 0.5 ? from.texture : to.texture;
            r.textureStrength = u < 0.5 ? from.textureStrength * (1.0 - u * 2.0)
                                        : to.textureStrength * ((u - 0.5) * 2.0);
            r.scanlineStrength = u < 0.5 ? from.scanlineStrength : to.scanlineStrength;
        }
    }
    return r;
}

bool ScreenExposure::isActive() const {
    if (!(strength > 1e-4))
        return false;
    auto mag = [](const CompositionPoint &p) { return std::hypot(p.x, p.y); };
    return (mag(constant) + mag(linearX) + mag(linearY) + mag(quadXX) + mag(quadYY) + mag(quadXY)) >
           0.25;
}

double ScreenEffectClip::edgeWeight(double time, double outputDuration) const {
    if (!contains(time) || duration <= 0.0)
        return 0.0;
    const double fade = std::min(0.18, duration * 0.3);
    if (fade <= 1e-6)
        return 1.0;
    double w = 1.0;
    if (startTime > 1e-4) {
        const double elapsed = time - startTime;
        if (elapsed < fade)
            w = std::min(w, hermite(elapsed / fade));
    }
    if (outputDuration <= 0.0 || endTime() < outputDuration - 1e-4) {
        const double remaining = endTime() - time;
        if (remaining < fade)
            w = std::min(w, hermite(remaining / fade));
    }
    return std::clamp(w, 0.0, 1.0);
}

ScreenEffectClip ScreenEffectClip::decode(const QJsonObject &o) {
    ScreenEffectClip c;
    c.id = uuid(o, "id");
    if (present(o, "timing")) {
        const auto t = object(o, "timing");
        c.startTime = requiredNumber(t, "startTime");
        c.duration = requiredNumber(t, "duration");
    } else {
        c.startTime = requiredNumber(o, "startTime");
        c.duration = requiredNumber(o, "duration");
    }
    if (present(o, "lens"))
        c.lens = RecordingLens::decode(object(o, "lens"));
    c.components = static_cast<uint32_t>(
        std::clamp<qint64>(integer(o, "components", LensComponents::appearance), 0, LensComponents::all));
    return c;
}

QJsonObject ScreenEffectClip::encode() const {
    QJsonObject o{{"id", id},
                  {"timing", QJsonObject{{"startTime", startTime}, {"duration", duration}}},
                  {"lens", lens.encode()}};
    if (components != LensComponents::appearance)
        o["components"] = qint64(components);
    return o;
}

ScreenLook evaluateScreenLook(const RecordingLens &sceneLens, double shotWeight,
                              const std::optional<RecordingLens> &shotOverride,
                              uint32_t shotOverrideComponents,
                              const QVector<ScreenEffectClip> &effectClips, double time,
                              double outputDuration) {
    const auto clampedScene = sceneLens.clamped();
    const ScreenLook sceneLook = ScreenLook::fromLens(clampedScene);
    const ScreenLook clean{};

    // Level 1 & 2: whole vs shotsOnly base.
    ScreenLook base = (clampedScene.editingScope() == ScreenEffectScope::whole) ? sceneLook : clean;
    const double sw = std::clamp(shotWeight, 0.0, 1.0);
    if (sw > 1e-5) {
        // Target shot look starts from sceneLook and applies per-shot override components.
        ScreenLook shotTarget = sceneLook;
        if (shotOverride && shotOverrideComponents != LensComponents::none) {
            const ScreenLook overrideLook = ScreenLook::fromLens(*shotOverride);
            shotTarget = ScreenLook::blend(shotTarget, overrideLook, 1.0, shotOverrideComponents);
        }
        base = ScreenLook::blend(base, shotTarget, sw, LensComponents::appearance);
    }

    // Level 4: timeline ScreenEffectClips layered in authored order with Hermite feathering.
    for (const auto &clip : effectClips) {
        const double w = clip.edgeWeight(time, outputDuration);
        if (w <= 1e-5)
            continue;
        const ScreenLook clipLook = ScreenLook::fromLens(clip.lens);
        const uint32_t comps =
            clip.components == LensComponents::none ? LensComponents::appearance : clip.components;
        base = ScreenLook::blend(base, clipLook, w, comps);
    }
    return base;
}

bool evaluateMotionBlurEnabled(const RecordingLens &sceneLens, double shotWeight,
                               const std::optional<RecordingLens> &shotOverride,
                               uint32_t shotOverrideComponents, double &outStrength) {
    if (shotWeight <= 1e-4) {
        outStrength = 0.0;
        return false;
    }
    bool enabled = sceneLens.motionBlur;
    double strength = std::clamp(sceneLens.motionBlurStrength, 0.0, 1.0);
    if (shotOverride && (shotOverrideComponents & LensComponents::motionBlur)) {
        enabled = shotOverride->motionBlur;
        strength = std::clamp(shotOverride->motionBlurStrength, 0.0, 1.0);
    }
    outStrength = enabled ? strength : 0.0;
    return enabled && outStrength > 1e-4;
}

bool PictureColor::isNeutral() const {
    return look == Look::natural && std::abs(saturation - 1.0) <= 1e-5 &&
           std::abs(brightness) <= 1e-5 && std::abs(contrast - 1.0) <= 1e-5 &&
           std::abs(warmth) <= 1e-5;
}

bool PictureColor::isValid() const {
    return finiteIn(saturation, 0.0, 1.8) && finiteIn(brightness, -0.5, 0.5) &&
           finiteIn(contrast, 0.5, 1.8) && finiteIn(warmth, -1.0, 1.0);
}

PictureColor PictureColor::clamped() const {
    PictureColor c = *this;
    auto safe = [](double v, double fb, double lo, double hi) {
        return std::clamp(std::isfinite(v) ? v : fb, lo, hi);
    };
    c.saturation = safe(c.saturation, 1.0, 0.0, 1.8);
    c.brightness = safe(c.brightness, 0.0, -0.5, 0.5);
    c.contrast = safe(c.contrast, 1.0, 0.5, 1.8);
    c.warmth = safe(c.warmth, 0.0, -1.0, 1.0);
    return c;
}

QString PictureColor::lookId(Look look) {
    return label(look, kPictureLooks);
}

std::optional<PictureColor::Look> PictureColor::parseLook(const QString &id) {
    const auto idx = kPictureLooks.indexOf(id);
    if (idx < 0)
        return std::nullopt;
    return static_cast<Look>(idx);
}

PictureColor PictureColor::blend(const PictureColor &from, const PictureColor &to, double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    PictureColor r;
    r.look = u < 0.5 ? from.look : to.look;
    r.saturation = lerp(from.saturation, to.saturation, u);
    r.brightness = lerp(from.brightness, to.brightness, u);
    r.contrast = lerp(from.contrast, to.contrast, u);
    r.warmth = lerp(from.warmth, to.warmth, u);
    return r;
}

PictureColor PictureColor::decode(const QJsonObject &o) {
    PictureColor c;
    c.look = enumeration(o, "look", kPictureLooks, Look::natural);
    c.saturation = number(o, "saturation", 1.0);
    c.brightness = number(o, "brightness", 0.0);
    c.contrast = number(o, "contrast", 1.0);
    c.warmth = number(o, "warmth", 0.0);
    return c;
}

QJsonObject PictureColor::encode() const {
    QJsonObject o{{"look", lookId(look)}, {"saturation", saturation}};
    if (std::abs(brightness) > 1e-6)
        o["brightness"] = brightness;
    if (std::abs(contrast - 1.0) > 1e-6)
        o["contrast"] = contrast;
    if (std::abs(warmth) > 1e-6)
        o["warmth"] = warmth;
    return o;
}

QVector<SceneLookDescriptor> builtInSceneLooks() {
    return {
        {SceneLookId::native, QStringLiteral("native"), QStringLiteral("原生"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0001")},
        {SceneLookId::presentation, QStringLiteral("presentation"), QStringLiteral("演示"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0002")},
        {SceneLookId::vertical, QStringLiteral("vertical"), QStringLiteral("竖屏"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0003")},
        {SceneLookId::square, QStringLiteral("square"), QStringLiteral("方寸"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0004")},
        {SceneLookId::cinema, QStringLiteral("cinema"), QStringLiteral("黑白"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0005")},
        {SceneLookId::walkthrough, QStringLiteral("walkthrough"), QStringLiteral("讲解"),
         QStringLiteral("446F6753-4351-4943-8C4B-4C4F4F4B0006")},
    };
}

std::optional<SceneLookId> parseSceneLookId(const QString &keyOrUuid) {
    for (const auto &d : builtInSceneLooks()) {
        if (d.key.compare(keyOrUuid, Qt::CaseInsensitive) == 0 ||
            d.presetUuid.compare(keyOrUuid, Qt::CaseInsensitive) == 0 || d.title == keyOrUuid) {
            return d.id;
        }
    }
    return std::nullopt;
}

RecorderProject applySceneLook(const RecorderProject &baseline, SceneLookId look, bool cameraOnly) {
    RecorderProject result = baseline;
    auto &canvas = result.canvas;
    QString pattern = QStringLiteral("黑曜石网格");
    double detail = 0.0, margin = 0.0, radius = 0.0;
    CanvasAspectRatio ratio = CanvasAspectRatio::landscape;
    bool includesInset = false;

    switch (look) {
    case SceneLookId::native:
        ratio = CanvasAspectRatio::landscape;
        pattern = QStringLiteral("黑曜石网格");
        detail = 0.0;
        margin = 0.0;
        radius = 0.0;
        break;
    case SceneLookId::presentation:
        ratio = CanvasAspectRatio::landscape;
        pattern = QStringLiteral("建筑极简点");
        detail = 0.54;
        margin = 104.0;
        radius = 21.0;
        includesInset = true;
        break;
    case SceneLookId::vertical:
        ratio = CanvasAspectRatio::portrait;
        pattern = QStringLiteral("暗夜星阵");
        detail = 0.48;
        margin = 65.0;
        radius = 32.0;
        break;
    case SceneLookId::square:
        ratio = CanvasAspectRatio::square;
        pattern = QStringLiteral("工程白网格");
        detail = 0.44;
        margin = 103.0;
        radius = 25.0;
        includesInset = true;
        break;
    case SceneLookId::cinema:
        ratio = CanvasAspectRatio::cinema;
        pattern = QStringLiteral("黑曜石网格");
        detail = 0.0;
        margin = 76.0;
        radius = 0.0;
        break;
    case SceneLookId::walkthrough:
        ratio = CanvasAspectRatio::standard;
        pattern = QStringLiteral("立体等角网");
        detail = 0.32;
        margin = 130.0;
        radius = 18.0;
        break;
    }

    canvas.aspectRatio = ratio;
    canvas.backgroundSource = {BackgroundSource::Kind::pattern, pattern};
    canvas.patternScale = 1.0;
    canvas.patternOpacity = detail;
    canvas.backgroundBlur = 0.0;
    canvas.padding = margin;
    canvas.contentPosition = {0.5, 0.5};
    canvas.contentScale = 1.0;
    canvas.screenFrame = ScreenFrameStyle::none;
    canvas.cornerRadius = radius;
    canvas.borderWidth = 0.0;
    canvas.insetOpacity = 0.0;
    canvas.shadowStrength = radius > 0.0 ? 0.26 : 0.0;
    canvas.pictureColor =
        PictureColor{look == SceneLookId::cinema ? PictureColor::Look::monochrome
                                                 : PictureColor::Look::natural,
                     1.0, 0.0, 1.0, 0.0};

    if (!cameraOnly) {
        result.camera.isHidden = !includesInset;
        if (includesInset) {
            result.camera.shape = CameraShape::circle;
            result.camera.size = look == SceneLookId::square ? 0.24 : 0.19;
            result.camera.position = {0.88, 0.86};
            result.camera.borderWidth = 3.0;
            result.camera.shadowStrength = 0.18;
        }
    }
    return result;
}

} // namespace dogsc
