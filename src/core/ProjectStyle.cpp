#include "ProjectStyle.h"
#include "JsonContract.h"
#include <QTextBoundaryFinder>
#include <cmath>
namespace dogsc {
namespace {
using namespace json;
const QStringList ratios{"适应", "16:9", "4:3", "9:16", "1:1", "3:4", "2.39:1", "1:2.39", "自定义"};
const QStringList resolutions{"原始素材", "1080p", "1440p", "4K"};
const QStringList frames{"none",
                         "windowLight",
                         "windowDark",
                         "browserLight",
                         "browserDark",
                         "devicePhone",
                         "deviceTablet",
                         "devicePhonePortrait",
                         "devicePhoneLandscape",
                         "deviceTabletPortrait",
                         "deviceTabletLandscape"};
const QStringList shapes{"方形", "横向", "纵向", "原始比例", "圆形"};
const QStringList clicks{"none", "ripple", "glow", "pulse", "burst"};
const QStringList openingPresets{"聚拢", "侧滑", "轻 3D"},
    openingElements{"屏幕", "摄像头", "贴图"};
const QStringList curves{"smooth", "swift", "gentle"},
    easings{"线性", "二次方缓动", "三次方缓动", "五次平滑", "弹簧", "自定义曲线"};
const QStringList backgroundKinds{"pattern",     "dynamicFlow",  "projectImage",
                                  "systemImage", "projectVideo", "systemVideo"};
QString prefixCharacters(const QString &text, int count) {
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    int end = 0;
    for (int i = 0; i < count; ++i) {
        const int next = finder.toNextBoundary();
        if (next < 0)
            return text;
        end = next;
    }
    return text.left(end);
}
HexColor color(const QJsonObject &o, const QString &key, HexColor fallback) {
    if (!present(o, key))
        return fallback;
    const auto parsed = HexColor::parse(requiredString(o, key));
    if (!parsed)
        fail(key);
    return *parsed;
}
ScreenFrameStyle frameStyle(const QJsonObject &o) {
    auto text = string(o, "screenFrame", "none");
    if (text == "paperWhite" || text == "graphite")
        text = "none";
    else if (QStringList{"cyberNeon", "titaniumBevel", "studioRim"}.contains(text))
        text = "windowDark";
    else if (QStringList{"frostedGlass", "vintageMac", "galleryArt"}.contains(text))
        text = "windowLight";
    return static_cast<ScreenFrameStyle>(choice(text, frames, "screenFrame"));
}
QVector<OpeningSequenceElement> elements(const QJsonObject &o, const QString &key,
                                         QVector<OpeningSequenceElement> fallback,
                                         bool appendMissing) {
    QVector<OpeningSequenceElement> result;
    if (!present(o, key))
        result = fallback;
    else
        for (const auto &entry : array(o, key)) {
            if (!entry.isString())
                fail(key);
            auto value =
                static_cast<OpeningSequenceElement>(choice(entry.toString(), openingElements, key));
            if (!result.contains(value))
                result.push_back(value);
        }
    if (appendMissing)
        for (int i = 0; i < 3; ++i) {
            const auto value = static_cast<OpeningSequenceElement>(i);
            if (!result.contains(value))
                result.push_back(value);
        }
    return result;
}
QJsonArray encodeElements(const QVector<OpeningSequenceElement> &values) {
    QJsonArray result;
    for (auto value : values)
        result.push_back(label(value, openingElements));
    return result;
}
BackgroundSource decodeBackground(const QJsonObject &o) {
    BackgroundSource result;
    result.kind = static_cast<BackgroundSource::Kind>(
        choice(requiredString(o, "kind"), backgroundKinds, "backgroundSource.kind"));
    switch (result.kind) {
    case BackgroundSource::Kind::pattern:
        result.value = requiredString(o, "patternPreset");
        choice(result.value, {"黑曜石网格", "工程白网格", "暗夜星阵", "建筑极简点", "立体等角网"},
               "patternPreset");
        break;
    case BackgroundSource::Kind::dynamicFlow:
        result.value = requiredString(o, "dynamicPreset");
        if (result.value == "旋转十字星阵")
            result.value = "赛博微流网格";
        choice(result.value, {"赛博微流网格", "星辉漫步点阵", "极光流体星云"}, "dynamicPreset");
        break;
    case BackgroundSource::Kind::projectImage:
    case BackgroundSource::Kind::projectVideo:
        result.value = requiredString(o, "relativePath");
        break;
    case BackgroundSource::Kind::systemImage:
    case BackgroundSource::Kind::systemVideo:
        result.value = requiredString(o, "absolutePath");
        break;
    }
    return result;
}
QJsonObject encodeBackground(const BackgroundSource &source) {
    QJsonObject result{{"kind", label(source.kind, backgroundKinds)}};
    switch (source.kind) {
    case BackgroundSource::Kind::pattern:
        result["patternPreset"] = source.value;
        break;
    case BackgroundSource::Kind::dynamicFlow:
        result["dynamicPreset"] = source.value;
        break;
    case BackgroundSource::Kind::projectImage:
    case BackgroundSource::Kind::projectVideo:
        result["relativePath"] = source.value;
        break;
    case BackgroundSource::Kind::systemImage:
    case BackgroundSource::Kind::systemVideo:
        result["absolutePath"] = source.value;
        break;
    }
    return result;
}
int even(double value) {
    return std::max(static_cast<int>(std::round(value / 2)) * 2, 2);
}
} // namespace
QString aspectRatioLabel(CanvasAspectRatio ratio) {
    return json::label(ratio, ratios);
}
QString resolutionLabel(CanvasResolution resolution) {
    return json::label(resolution, resolutions);
}
NormalizedCrop NormalizedCrop::clamped(double minimumSize) const {
    const double minimum = std::clamp(minimumSize, .001, 1.0),
                 safeX = std::clamp(x, 0.0, 1 - minimum), safeY = std::clamp(y, 0.0, 1 - minimum);
    return {safeX, safeY, std::clamp(width, minimum, 1 - safeX),
            std::clamp(height, minimum, 1 - safeY)};
}
NormalizedCrop NormalizedCrop::fromEdges(double left, double right, double top, double bottom,
                                         double minimumSize) {
    const double minimum = std::clamp(minimumSize, .001, 1.0),
                 l = std::clamp(left, 0.0, 1 - minimum), t = std::clamp(top, 0.0, 1 - minimum);
    const double r = std::clamp(right, 0.0, 1 - l - minimum),
                 b = std::clamp(bottom, 0.0, 1 - t - minimum);
    return {l, t, 1 - l - r, 1 - t - b};
}
ScreenFrameDefaults screenFrameDefaults(ScreenFrameStyle style) {
    ScreenFrameDefaults result;
    switch (style) {
    case ScreenFrameStyle::none:
        break;
    case ScreenFrameStyle::windowLight:
    case ScreenFrameStyle::windowDark:
        result.toolbarScale = .90;
        result.outerRadius = 18;
        result.contentRadius = 0;
        result.shadowStrength = style == ScreenFrameStyle::windowLight ? .22 : .30;
        break;
    case ScreenFrameStyle::browserLight:
    case ScreenFrameStyle::browserDark:
        result.toolbarScale = 1.08;
        result.outerRadius = 22;
        result.contentRadius = 0;
        result.shadowStrength = style == ScreenFrameStyle::browserLight ? .22 : .30;
        break;
    case ScreenFrameStyle::devicePhone:
    case ScreenFrameStyle::devicePhonePortrait:
    case ScreenFrameStyle::devicePhoneLandscape:
        result.frameScale = .90;
        result.outerRadius = 64;
        result.contentRadius = 40;
        result.shadowStrength = .24;
        break;
    case ScreenFrameStyle::deviceTablet:
    case ScreenFrameStyle::deviceTabletPortrait:
    case ScreenFrameStyle::deviceTabletLandscape:
        result.outerRadius = 48;
        result.contentRadius = 24;
        result.shadowStrength = .24;
        break;
    }
    return result;
}
void CanvasStyle::applyScreenFrameStyle(ScreenFrameStyle style) {
    const auto preset = screenFrameDefaults(style);
    screenFrame = style;
    screenFrameScale = preset.frameScale;
    screenFrameToolbarScale = preset.toolbarScale;
    screenFrameOuterCornerRadius = preset.outerRadius;
    screenFrameContentCornerRadius = preset.contentRadius;
    cornerRadius = preset.contentRadius;
    borderWidth = preset.borderWidth;
    borderColor = preset.borderColor;
    shadowStrength = preset.shadowStrength;
}
std::optional<double> CanvasStyle::fixedAspectRatio() const {
    switch (aspectRatio) {
    case CanvasAspectRatio::adaptive:
        return std::nullopt;
    case CanvasAspectRatio::landscape:
        return 16.0 / 9;
    case CanvasAspectRatio::standard:
        return 4.0 / 3;
    case CanvasAspectRatio::portrait:
        return 9.0 / 16;
    case CanvasAspectRatio::square:
        return 1;
    case CanvasAspectRatio::standardPortrait:
        return 3.0 / 4;
    case CanvasAspectRatio::cinema:
        return 2.39;
    case CanvasAspectRatio::cinemaPortrait:
        return 1 / 2.39;
    case CanvasAspectRatio::custom:
        return customAspectRatio(customWidth, customHeight);
    }
    return std::nullopt;
}
QSize CanvasStyle::pixelDimensions(CanvasResolution resolution,
                                   std::optional<double> sourceAspectRatio,
                                   std::optional<QSize> sourcePixelSize) const {
    if (resolution == CanvasResolution::source) {
        const auto source = sourcePixelSize.value_or(QSize{1920, 1080});
        const auto cropped = crop.clamped();
        const double width = std::max(source.width() * cropped.width, 2.0),
                     height = std::max(source.height() * cropped.height, 2.0);
        if (aspectRatio == CanvasAspectRatio::adaptive)
            return {even(width), even(height)};
        const double ratio = fixedAspectRatio().value_or(width / height);
        return width / height >= ratio ? QSize{even(height * ratio), even(height)}
                                       : QSize{even(width), even(width / ratio)};
    }
    const int shortEdge = resolution == CanvasResolution::fullHD   ? 1080
                          : resolution == CanvasResolution::quadHD ? 1440
                                                                   : 2160,
              longEdge = resolution == CanvasResolution::fullHD   ? 1920
                         : resolution == CanvasResolution::quadHD ? 2560
                                                                  : 3840;
    switch (aspectRatio) {
    case CanvasAspectRatio::adaptive: {
        const double ratio = std::clamp(sourceAspectRatio.value_or(16.0 / 9), .2, 5.0);
        return ratio >= 1 ? QSize{longEdge, even(longEdge / ratio)}
                          : QSize{even(longEdge * ratio), longEdge};
    }
    case CanvasAspectRatio::landscape:
        return {shortEdge * 16 / 9, shortEdge};
    case CanvasAspectRatio::standard:
        return {shortEdge * 4 / 3, shortEdge};
    case CanvasAspectRatio::portrait:
        return {shortEdge, shortEdge * 16 / 9};
    case CanvasAspectRatio::square:
        return {shortEdge, shortEdge};
    case CanvasAspectRatio::standardPortrait:
        return {shortEdge, shortEdge * 4 / 3};
    case CanvasAspectRatio::cinema:
    case CanvasAspectRatio::cinemaPortrait:
    case CanvasAspectRatio::custom: {
        const double ratio = fixedAspectRatio().value_or(1);
        return ratio >= 1 ? QSize{longEdge, even(longEdge / ratio)}
                          : QSize{even(longEdge * ratio), longEdge};
    }
    }
    return {};
}
CanvasStyle CanvasStyle::decode(const QJsonObject &o) {
    using namespace json;
    CanvasStyle result;
    result.aspectRatio = enumeration(o, "aspectRatio", ratios, result.aspectRatio);
    if (present(o, "customAspectRatio")) {
        const auto custom = object(o, "customAspectRatio");
        result.customWidth = requiredNumber(custom, "width");
        result.customHeight = requiredNumber(custom, "height");
    }
    if (present(o, "backgroundSource"))
        result.backgroundSource = decodeBackground(object(o, "backgroundSource"));
    result.padding = number(o, "padding", 100);
    result.contentScale = number(o, "contentScale", 1);
    result.contentPosition = point(o, "contentPosition", {.5, .5});
    if (present(o, "crop")) {
        const auto c = object(o, "crop");
        result.crop = NormalizedCrop{requiredNumber(c, "x"), requiredNumber(c, "y"),
                                     requiredNumber(c, "width"), requiredNumber(c, "height")}
                          .clamped();
    }
    result.cornerRadius = number(o, "cornerRadius", 24);
    result.borderWidth = number(o, "borderWidth", 0);
    result.borderColor = color(o, "borderHex", {HexColor::white});
    result.shadowStrength = number(o, "shadowStrength", .28);
    result.backgroundBlur = number(o, "backgroundBlur", 0);
    result.insetOpacity = number(o, "insetOpacity", .125);
    result.screenFrame = frameStyle(o);
    result.screenFrameScale = std::clamp(number(o, "screenFrameScale", 1), .6, 1.6);
    result.screenFrameToolbarScale = std::clamp(number(o, "screenFrameToolbarScale", 1), .65, 1.6);
    result.screenFrameOuterCornerRadius = optionalNumber(o, "screenFrameOuterCornerRadius");
    if (result.screenFrameOuterCornerRadius)
        *result.screenFrameOuterCornerRadius =
            std::clamp(*result.screenFrameOuterCornerRadius, 0.0, 160.0);
    result.screenFrameContentCornerRadius = optionalNumber(o, "screenFrameContentCornerRadius");
    if (result.screenFrameContentCornerRadius)
        *result.screenFrameContentCornerRadius =
            std::clamp(*result.screenFrameContentCornerRadius, 0.0, 160.0);
    result.screenFrameTitle = prefixCharacters(string(o, "screenFrameTitle", {}), 120);
    result.screenFrameBrowserAddress =
        prefixCharacters(string(o, "screenFrameBrowserAddress", {}), 240);
    result.patternScale = std::clamp(number(o, "patternScale", 1), .4, 6.0);
    result.patternOpacity = std::clamp(number(o, "patternOpacity", 1), 0.0, 1.0);
    if (present(o, "lens") && o.value("lens").isObject())
        result.lens = RecordingLens::decode(o.value("lens").toObject());
    if (present(o, "pictureColor") && o.value("pictureColor").isObject())
        result.pictureColor = PictureColor::decode(o.value("pictureColor").toObject());
    if (present(o, "keyboardHints") && o.value("keyboardHints").isObject())
        result.keyboardHints = KeyboardHintStyle::decode(o.value("keyboardHints").toObject());
    return result;
}
QJsonObject CanvasStyle::encode() const {
    using namespace json;
    const auto c = crop.clamped();
    QJsonObject result{
        {"aspectRatio", aspectRatioLabel(aspectRatio)},
        {"customAspectRatio", QJsonObject{{"width", customWidth}, {"height", customHeight}}},
        {"backgroundSource", encodeBackground(backgroundSource)},
        {"padding", padding},
        {"contentScale", contentScale},
        {"contentPosition", encodePoint(contentPosition)},
        {"crop", QJsonObject{{"x", c.x}, {"y", c.y}, {"width", c.width}, {"height", c.height}}},
        {"cornerRadius", cornerRadius},
        {"borderWidth", borderWidth},
        {"borderHex", borderColor.hexString()},
        {"shadowStrength", shadowStrength},
        {"backgroundBlur", backgroundBlur},
        {"insetOpacity", insetOpacity},
        {"screenFrame", label(screenFrame, frames)},
        {"screenFrameScale", screenFrameScale},
        {"screenFrameToolbarScale", screenFrameToolbarScale},
        {"screenFrameTitle", screenFrameTitle},
        {"screenFrameBrowserAddress", screenFrameBrowserAddress},
        {"patternScale", patternScale},
        {"patternOpacity", patternOpacity}};
    encodeOptional(result, "screenFrameOuterCornerRadius", screenFrameOuterCornerRadius);
    encodeOptional(result, "screenFrameContentCornerRadius", screenFrameContentCornerRadius);
    if (!lens.isDefault())
        result["lens"] = lens.encode();
    if (!pictureColor.isNeutral())
        result["pictureColor"] = pictureColor.encode();
    if (!keyboardHints.isDefault())
        result["keyboardHints"] = keyboardHints.encode();
    return result;
}
AudioStyle AudioStyle::decode(const QJsonObject &o) {
    using namespace json;
    AudioStyle out{boolean(o, "isSystemMuted", false), boolean(o, "isMicrophoneMuted", false),
                   std::clamp(number(o, "systemVolume", .82), 0.0, 1.0),
                   std::clamp(number(o, "microphoneVolume", .9), 0.0, 1.0)};
    if (present(o, "interactionSound") && o.value("interactionSound").isObject())
        out.interactionSound = InteractionSoundMix::decode(o.value("interactionSound").toObject());
    return out;
}
QJsonObject AudioStyle::encode() const {
    QJsonObject out{{"isSystemMuted", isSystemMuted},
                    {"isMicrophoneMuted", isMicrophoneMuted},
                    {"systemVolume", systemVolume},
                    {"microphoneVolume", microphoneVolume}};
    if (!interactionSound.isDefault())
        out["interactionSound"] = interactionSound.encode();
    return out;
}
CameraBeautySettings CameraBeautySettings::decode(const QJsonObject &o) {
    using namespace json;
    return CameraBeautySettings{number(o, "smoothing", 0), number(o, "whitening", 0)}.clamped();
}
QJsonObject CameraBeautySettings::encode() const {
    const auto safe = clamped();
    return {{"smoothing", safe.smoothing}, {"whitening", safe.whitening}};
}
CameraStyle CameraStyle::decode(const QJsonObject &o) {
    using namespace json;
    CameraStyle result;
    auto text = string(o, "shape", "方形");
    if (text == "圆角矩形")
        text = "横向";
    else if (text == "连续圆角")
        text = "方形";
    const auto shape = shapes.indexOf(text);
    result.shape = shape >= 0 ? static_cast<CameraShape>(shape) : CameraShape::square;
    result.position = point(o, "position", {.96, .47});
    result.size = number(o, "size", .29);
    result.borderWidth = number(o, "borderWidth", 3);
    result.shadowStrength = number(o, "shadowStrength", .25);
    result.roundness = number(o, "roundness", .5);
    result.isMirrored = boolean(o, "isMirrored", true);
    result.isHidden = boolean(o, "isHidden", false);
    result.scaleDuringZoom = number(o, "scaleDuringZoom", .7);
    result.contentPosition = point(o, "contentPosition", {.5, .5});
    result.contentScale = number(o, "contentScale", 1);
    if (present(o, "beauty") && o.value("beauty").isObject())
        result.beauty = CameraBeautySettings::decode(o.value("beauty").toObject());
    return result;
}
QJsonObject CameraStyle::encode() const {
    QJsonObject out{{"shape", json::label(shape, shapes)},
                    {"position", json::encodePoint(position)},
                    {"size", size},
                    {"borderWidth", borderWidth},
                    {"shadowStrength", shadowStrength},
                    {"roundness", roundness},
                    {"isMirrored", isMirrored},
                    {"isHidden", isHidden},
                    {"scaleDuringZoom", scaleDuringZoom},
                    {"contentPosition", json::encodePoint(contentPosition)},
                    {"contentScale", contentScale}};
    if (beauty.isEnabled())
        out["beauty"] = beauty.encode();
    return out;
}
QVector<OpeningSequenceElement> OpeningSequence::availableElements(bool hasCamera,
                                                                   bool hasOpeningSticker) const {
    QVector<OpeningSequenceElement> result;
    for (const auto element : elementOrder)
        if (element == OpeningSequenceElement::screen ||
            (element == OpeningSequenceElement::camera && hasCamera) ||
            (element == OpeningSequenceElement::stickers && hasOpeningSticker))
            result.push_back(element);
    return result;
}
QVector<OpeningSequenceElement>
OpeningSequence::participatingElements(bool hasCamera, bool hasOpeningSticker) const {
    QVector<OpeningSequenceElement> result;
    for (const auto element : availableElements(hasCamera, hasOpeningSticker))
        if (includedElements.contains(element))
            result.push_back(element);
    return result;
}double OpeningSequence::maximumStagger(int count) const {
    return count <= 1 ? 1.2 : std::min(1.2, std::max(duration - .18, 0.0) / (count - 1));
}
void OpeningSequence::normalizeTiming() {
    duration = std::clamp(std::isfinite(duration) ? duration : 2.2, .4, 8.0);
    stagger = std::clamp(std::isfinite(stagger) ? stagger : .16, 0.0,
                         maximumStagger(static_cast<int>(includedElements.size())));
}
OpeningSequence OpeningSequence::decode(const QJsonObject &o) {
    using namespace json;
    OpeningSequence result;
    result.isEnabled = boolean(o, "isEnabled", false);
    result.preset = enumeration(o, "preset", openingPresets, result.preset);
    result.motionCurve = enumeration(o, "motionCurve", curves, result.motionCurve);
    result.duration = number(o, "duration", 2.2);
    result.stagger = number(o, "stagger", .16);
    result.includedElements = elements(o, "includedElements", result.includedElements, false);
    result.elementOrder = elements(o, "elementOrder", result.elementOrder, true);
    result.normalizeTiming();
    return result;
}
QJsonObject OpeningSequence::encode() const {
    return {{"isEnabled", isEnabled},
            {"preset", json::label(preset, openingPresets)},
            {"motionCurve", json::label(motionCurve, curves)},
            {"duration", duration},
            {"stagger", stagger},
            {"includedElements", encodeElements(includedElements)},
            {"elementOrder", encodeElements(elementOrder)}};
}
double CursorStyle::clickEffectDuration() const {
    switch (clickEffectStyle) {
    case CursorClickEffectStyle::none:
        return 0;
    case CursorClickEffectStyle::ripple:
        return .36;
    case CursorClickEffectStyle::glow:
        return .32;
    case CursorClickEffectStyle::pulse:
        return .38;
    case CursorClickEffectStyle::burst:
        return .22;
    }
    return 0;
}
void CursorStyle::setShowsClickEffect(bool enabled) {
    if (!enabled)
        clickEffectStyle = CursorClickEffectStyle::none;
    else if (clickEffectStyle == CursorClickEffectStyle::none)
        clickEffectStyle = CursorClickEffectStyle::ripple;
}
CursorStyle CursorStyle::decode(const QJsonObject &o) {
    using namespace json;
    CursorStyle result;
    if (present(o, "assetID"))
        result.assetId = requiredString(o, "assetID");
    else {
        const auto appearance = string(o, "appearance", "系统箭头");
        const int index =
            choice(appearance, {"系统箭头", "指向手势", "十字准星", "隐藏"}, "appearance");
        result.assetId = QStringList{"system.arrow", "system.pointing-hand", "system.crosshair",
                                     "system.hidden"}[index];
    }
    if (result.assetId.isEmpty())
        result.assetId = "system.arrow";
    if (present(o, "clickEffectStyle"))
        result.clickEffectStyle =
            enumeration(o, "clickEffectStyle", clicks, result.clickEffectStyle);
    else if (present(o, "showsClickEffect"))
        result.clickEffectStyle = boolean(o, "showsClickEffect", true)
                                      ? CursorClickEffectStyle::ripple
                                      : CursorClickEffectStyle::none;
    result.size = std::clamp(number(o, "size", CursorStyle::legacyDefaultSize), .25, 6.0);
    if (present(o, "isVisible"))
        result.isVisible = boolean(o, "isVisible", true);
    else
        result.isVisible = (result.assetId != QLatin1String("system.hidden"));
    result.pressesOnClick = boolean(o, "pressesOnClick", true);
    result.timeOffset = std::clamp(number(o, "timeOffset", 0.0), -0.5, 0.5);
    result.hideWhenIdle = boolean(o, "hideWhenIdle", false);
    result.idleDelay = std::clamp(number(o, "idleDelay", 1.2), .2, 8.0);
    if (present(o, "clickColor"))
        result.clickColor = color(o, "clickColor", {});
    result.clickOpacity = std::clamp(number(o, "clickOpacity", .8), .05, 1.0);
    result.clickScale = std::clamp(number(o, "clickScale", 1), .4, 3.0);
    result.motionTiltStrength = std::clamp(number(o, "motionTiltStrength", 2), 2.0, 4.0);
    return result;
}
QJsonObject CursorStyle::encode() const {
    QJsonObject result{{"assetID", assetId},
                       {"size", size},
                       {"hideWhenIdle", hideWhenIdle},
                       {"idleDelay", idleDelay},
                       {"showsClickEffect", showsClickEffect()},
                       {"clickEffectStyle", json::label(clickEffectStyle, clicks)},
                       {"clickOpacity", clickOpacity},
                       {"clickScale", clickScale}};
    if (!isVisible)
        result["isVisible"] = false;
    if (!pressesOnClick)
        result["pressesOnClick"] = false;
    if (std::abs(timeOffset) > 1e-6)
        result["timeOffset"] = timeOffset;
    // Upstream's custom encoder omits motionTiltStrength; recorded in port notes.
    if (clickColor)
        result["clickColor"] = clickColor->hexString();
    return result;
}
MotionStyle MotionStyle::decode(const QJsonObject &o) {
    using namespace json;
    MotionStyle result;
    result.screen = enumeration(o, "screen", {"聚焦", "平滑"}, result.screen);
    result.cursor = enumeration(o, "cursor", {"平滑", "适中", "快速", "无"}, result.cursor);
    result.screenSpringMass = number(o, "screenSpringMass", 2.4);
    result.screenSpringStiffness = number(o, "screenSpringStiffness", 210);
    result.screenSpringDamping = number(o, "screenSpringDamping", 42);
    result.cursorSpringMass = number(o, "cursorSpringMass", 2.8);
    result.cursorSpringStiffness = number(o, "cursorSpringStiffness", 450);
    result.cursorSpringDamping = number(o, "cursorSpringDamping", 66);
    result.defaultZoomEasing =
        enumeration(o, "defaultZoomEasing", easings, result.defaultZoomEasing);
    result.defaultZoomTransitionDuration =
        std::clamp(number(o, "defaultZoomTransitionDuration", .7), 0.0, 5.0);
    result.defaultZoomScale = optionalNumber(o, "defaultZoomScale");
    if (present(o, "defaultScreenMotion"))
        result.defaultScreenMotion = object(o, "defaultScreenMotion");
    return result;
}
QJsonObject MotionStyle::encode() const {
    QJsonObject result{{"screen", json::label(screen, {"聚焦", "平滑"})},
                       {"cursor", json::label(cursor, {"平滑", "适中", "快速", "无"})},
                       {"screenSpringMass", screenSpringMass},
                       {"screenSpringStiffness", screenSpringStiffness},
                       {"screenSpringDamping", screenSpringDamping},
                       {"cursorSpringMass", cursorSpringMass},
                       {"cursorSpringStiffness", cursorSpringStiffness},
                       {"cursorSpringDamping", cursorSpringDamping},
                       {"defaultZoomEasing", json::label(defaultZoomEasing, easings)},
                       {"defaultZoomTransitionDuration", defaultZoomTransitionDuration}};
    json::encodeOptional(result, "defaultZoomScale", defaultZoomScale);
    if (defaultScreenMotion)
        result["defaultScreenMotion"] = *defaultScreenMotion;
    return result;
}
} // namespace dogsc
