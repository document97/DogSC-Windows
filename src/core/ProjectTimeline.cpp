#include "ProjectTimeline.h"
#include "JsonContract.h"
#include <cmath>
namespace dogsc {
namespace {
using namespace json;
const QStringList easings{"线性", "二次方缓动", "三次方缓动", "五次平滑", "弹簧", "自定义曲线"};
const QStringList transitions{"none", "linear", "smooth"};
const QStringList animations{
    "none",      "fade",         "pop",           "slideLeft",       "slideRight",      "slideUp",
    "slideDown", "slideTopLeft", "slideTopRight", "slideBottomLeft", "slideBottomRight"};
const QStringList curves{"smooth", "swift", "gentle"};
CompositionPoint requiredPoint(const QJsonObject &o, const QString &key) {
    const auto p = requiredObject(o, key);
    return {requiredNumber(p, "x"), requiredNumber(p, "y")};
}
std::optional<QString> optionalUUID(const QJsonObject &o, const QString &key) {
    return present(o, key) ? std::optional{uuid(o, key)} : std::nullopt;
}
template <class T> QVector<T> decodeClips(const QJsonObject &o, const QString &key) {
    QVector<T> result;
    for (const auto &v : array(o, key)) {
        if (!v.isObject())
            fail(key);
        result.push_back(T::decode(v.toObject()));
    }
    return result;
}
template <class T> QJsonArray encodeClips(const QVector<T> &clips) {
    QJsonArray result;
    for (const auto &clip : clips)
        result.append(clip.encode());
    return result;
}
} // namespace
SourceSequence SourceSequence::decode(const QJsonObject &o) {
    const auto kind = requiredString(o, "kind");
    if (kind == "fullRecording")
        return {};
    if (kind != "edited" || !present(o, "segments"))
        fail("sourceSequence");
    QVector<Segment> segments;
    for (const auto &v : array(o, "segments")) {
        if (!v.isObject())
            fail("segments");
        const auto s = v.toObject();
        double rate = number(s, "playbackRate", 1);
        if (!std::isfinite(rate) || rate <= 0)
            rate = 1;
        Segment seg;
        seg.id = uuid(s, "id");
        seg.sourceStart = requiredNumber(s, "sourceStart");
        seg.sourceDuration = requiredNumber(s, "sourceDuration");
        seg.playbackRate = rate;
        if (present(s, "sourceID"))
            seg.sourceId = uuid(s, "sourceID");
        else if (present(s, "sourceId"))
            seg.sourceId = uuid(s, "sourceId");
        if (present(s, "mediaPath"))
            seg.mediaPath = string(s, "mediaPath");
        if (present(s, "mediaName"))
            seg.mediaName = string(s, "mediaName");
        if (present(s, "mediaFileDuration"))
            seg.mediaFileDuration = number(s, "mediaFileDuration", 0);
        seg.isFreezeFrame = boolean(s, "isFreezeFrame", false);
        if (present(s, "mediaRotation"))
            seg.mediaRotation = MediaRotation::decodeOptional(object(s, "mediaRotation"));
        segments.push_back(std::move(seg));
    }
    return {segments};
}
QJsonObject SourceSequence::encode() const {
    if (!segments)
        return {{"kind", "fullRecording"}};
    QJsonArray values;
    for (const auto &s : *segments) {
        QJsonObject obj{{"id", s.id},
                        {"sourceStart", s.sourceStart},
                        {"sourceDuration", s.sourceDuration},
                        {"playbackRate", s.playbackRate}};
        if (!s.sourceId.isEmpty() && s.sourceId != QLatin1String(kPrimaryRecordingSourceId))
            obj["sourceID"] = s.sourceId;
        if (!s.mediaPath.isEmpty()) {
            obj["mediaPath"] = s.mediaPath;
            if (!s.mediaName.isEmpty())
                obj["mediaName"] = s.mediaName;
            if (s.mediaFileDuration > 0)
                obj["mediaFileDuration"] = s.mediaFileDuration;
        }
        if (s.isFreezeFrame)
            obj["isFreezeFrame"] = true;
        if (s.mediaRotation && !s.mediaRotation->isIdentity())
            obj["mediaRotation"] = s.mediaRotation->encode();
        values.append(obj);
    }
    return {{"kind", "edited"}, {"segments", values}};
}
double TransitionTiming::requestedReturnDuration(double fallback) const {
    return preferredReturnDuration.value_or(returnDuration > .0001 ? returnDuration
                                                                   : std::max(fallback, 0.0));
}
void TransitionTiming::preserveTransitionIntent(double fallback) {
    if (!preferredLeadInDuration)
        preferredLeadInDuration = leadInDuration;
    if (!preferredReturnDuration)
        preferredReturnDuration = requestedReturnDuration(fallback);
}
TransitionTiming TransitionTiming::decode(const QJsonObject &o) {
    TransitionTiming t;
    t.startTime = requiredNumber(o, "startTime");
    t.duration = requiredNumber(o, "duration");
    t.leadInDuration = std::clamp(number(o, "leadInDuration", .55), 0.0, 5.0);
    t.leadInProgressOffset = std::clamp(number(o, "leadInProgressOffset", 0), 0.0, 1.0);
    t.easing = enumeration(o, "easing", easings, ZoomEasingPreset::cubic);
    if (present(o, "customCurve")) {
        const auto c = object(o, "customCurve");
        t.customCurve = {requiredNumber(c, "x1"), requiredNumber(c, "y1"), requiredNumber(c, "x2"),
                         requiredNumber(c, "y2")};
    }
    t.returnDuration = std::clamp(number(o, "returnDuration", 0), 0.0, 5.0);
    t.returnProgressOffset = std::clamp(number(o, "returnProgressOffset", 0), 0.0, 1.0);
    t.preferredLeadInDuration = optionalNumber(o, "preferredLeadInDuration");
    t.preferredReturnDuration = optionalNumber(o, "preferredReturnDuration");
    return t;
}
QJsonObject TransitionTiming::encode() const {
    QJsonObject o{{"startTime", startTime},
                  {"duration", duration},
                  {"leadInDuration", leadInDuration},
                  {"leadInProgressOffset", leadInProgressOffset},
                  {"easing", label(easing, easings)},
                  {"customCurve", QJsonObject{{"x1", customCurve.x1},
                                              {"y1", customCurve.y1},
                                              {"x2", customCurve.x2},
                                              {"y2", customCurve.y2}}},
                  {"returnDuration", returnDuration},
                  {"returnProgressOffset", returnProgressOffset}};
    encodeOptional(o, "preferredLeadInDuration", preferredLeadInDuration);
    encodeOptional(o, "preferredReturnDuration", preferredReturnDuration);
    return o;
}
VideoAudioOrigin VideoAudioOrigin::decode(const QJsonObject &o) {
    VideoAudioOrigin v;
    v.group = uuid(o, "group");
    v.isRecordingSound = boolean(o, "isRecordingSound", false);
    v.normalizesAsVoice = boolean(o, "normalizesAsVoice", false);
    v.microphone = boolean(o, "microphone", false);
    v.videoTimeAtAudioZero = number(o, "videoTimeAtAudioZero", 0);
    v.videoSecondsPerAudioSecond = number(o, "videoSecondsPerAudioSecond", 1);
    v.videoRateAtDetach = number(o, "videoRateAtDetach", 1);
    return v;
}
QJsonObject VideoAudioOrigin::encode() const {
    return {{"group", group},
            {"isRecordingSound", isRecordingSound},
            {"normalizesAsVoice", normalizesAsVoice},
            {"microphone", microphone},
            {"videoTimeAtAudioZero", videoTimeAtAudioZero},
            {"videoSecondsPerAudioSecond", videoSecondsPerAudioSecond},
            {"videoRateAtDetach", videoRateAtDetach}};
}
VideoAudioPart VideoAudioPart::decode(const QJsonObject &o) {
    VideoAudioPart p;
    p.sourcePath = requiredString(o, "sourcePath");
    p.videoStart = number(o, "videoStart", 0);
    p.videoDuration = number(o, "videoDuration", 0);
    p.sourceStart = number(o, "sourceStart", 0);
    p.playbackRate = number(o, "playbackRate", 1);
    p.volume = number(o, "volume", 1);
    p.isMuted = boolean(o, "isMuted", false);
    p.fadeIn = number(o, "fadeIn", 0);
    p.fadeOut = number(o, "fadeOut", 0);
    p.isRecordingSound = boolean(o, "isRecordingSound", false);
    p.normalizesAsVoice = boolean(o, "normalizesAsVoice", false);
    p.microphone = boolean(o, "microphone", false);
    return p;
}
QJsonObject VideoAudioPart::encode() const {
    return {{"sourcePath", sourcePath},
            {"videoStart", videoStart},
            {"videoDuration", videoDuration},
            {"sourceStart", sourceStart},
            {"playbackRate", playbackRate},
            {"volume", volume},
            {"isMuted", isMuted},
            {"fadeIn", fadeIn},
            {"fadeOut", fadeOut},
            {"isRecordingSound", isRecordingSound},
            {"normalizesAsVoice", normalizesAsVoice},
            {"microphone", microphone}};
}
VideoAudioAttachment VideoAudioAttachment::decode(const QJsonObject &o) {
    VideoAudioAttachment a;
    const auto mode = string(o, "mode", "detached");
    a.mode = (mode == "linked") ? Mode::linked : Mode::detached;
    if (present(o, "group"))
        a.group = uuid(o, "group");
    a.parts = decodeClips<VideoAudioPart>(o, "parts");
    return a;
}
QJsonObject VideoAudioAttachment::encode() const {
    QJsonObject o{{"mode", mode == Mode::linked ? "linked" : "detached"}};
    if (!group.isEmpty())
        o["group"] = group;
    if (!parts.isEmpty())
        o["parts"] = encodeClips(parts);
    return o;
}
bool PrimarySegmentAudioOverrides::isEmpty() const {
    return !systemVolume && !microphoneVolume && !isSystemMuted && !isMicrophoneMuted &&
           !videoAudio;
}
PrimarySegmentAudioOverrides PrimarySegmentAudioOverrides::decode(const QJsonObject &o) {
    PrimarySegmentAudioOverrides a;
    // Synthesized Swift decoding does not invoke the clamping convenience initializer.
    a.systemVolume = optionalNumber(o, "systemVolume");
    a.microphoneVolume = optionalNumber(o, "microphoneVolume");
    if (present(o, "isSystemMuted"))
        a.isSystemMuted = boolean(o, "isSystemMuted", false);
    if (present(o, "isMicrophoneMuted"))
        a.isMicrophoneMuted = boolean(o, "isMicrophoneMuted", false);
    if (present(o, "videoAudio"))
        a.videoAudio = VideoAudioAttachment::decode(object(o, "videoAudio"));
    return a;
}
QJsonObject PrimarySegmentAudioOverrides::encode() const {
    QJsonObject o;
    encodeOptional(o, "systemVolume", systemVolume);
    encodeOptional(o, "microphoneVolume", microphoneVolume);
    if (isSystemMuted)
        o["isSystemMuted"] = *isSystemMuted;
    if (isMicrophoneMuted)
        o["isMicrophoneMuted"] = *isMicrophoneMuted;
    if (videoAudio)
        o["videoAudio"] = videoAudio->encode();
    return o;
}
ScreenMotionState ScreenMotionState::decode(const QJsonObject &o) {
    return {requiredPoint(o, "position"),   requiredNumber(o, "scale"),
            requiredNumber(o, "rotationX"), requiredNumber(o, "rotationY"),
            requiredNumber(o, "rotationZ"), requiredNumber(o, "perspective")};
}
QJsonObject ScreenMotionState::encode() const {
    return {{"position", encodePoint(position)},
            {"scale", scale},
            {"rotationX", rotationX},
            {"rotationY", rotationY},
            {"rotationZ", rotationZ},
            {"perspective", perspective}};
}
ScreenMotionClip ScreenMotionClip::decode(const QJsonObject &o) {
    ScreenMotionClip c;
    c.id = uuid(o, "id");
    c.timing = TransitionTiming::decode(requiredObject(o, "timing"));
    c.target = ScreenMotionState::decode(requiredObject(o, "target"));
    c.groupID = optionalUUID(o, "groupID");
    if (present(o, "focusEffect"))
        c.focusEffect = FocusEffect::decode(object(o, "focusEffect"));
    if (present(o, "lens") && o.value("lens").isObject()) {
        c.lens = RecordingLens::decode(o.value("lens").toObject());
        c.lensComponents = static_cast<uint32_t>(std::clamp<qint64>(
            integer(o, "lensComponents", LensComponents::appearance), 0, LensComponents::all));
    }
    c.origin = enumeration(o, "origin", {"automatic", "manual"}, ZoomOrigin::manual);
    c.dynamicTilt = boolean(o, "dynamicTilt", false);
    const QString paceStr = string(o, "paceMode");
    c.paceMode = (paceStr == QStringLiteral("缓缓推进") || paceStr == QLatin1String("slowPush"))
                     ? MotionPaceMode::slowPush
                     : MotionPaceMode::hold;
    return c;
}
ZoomClip ScreenMotionClip::automaticFocusProxyClip() const {
    ZoomClip proxy;
    proxy.id = id;
    proxy.startTime = timing.startTime;
    proxy.endTime = timing.startTime + std::max(timing.duration, 0.01);
    proxy.scale = std::max(target.scale, 1.35);
    proxy.focus = target.position;
    proxy.origin = ZoomOrigin::automatic;
    proxy.paceMode = paceMode;
    proxy.easing = timing.easing;
    proxy.customCurve = timing.customCurve;
    proxy.enterDuration = paceMode == MotionPaceMode::slowPush ? timing.duration : timing.leadInDuration;
    proxy.exitDuration = timing.returnDuration;
    proxy.enterProgressOffset = timing.leadInProgressOffset;
    proxy.exitProgressOffset = timing.returnProgressOffset;
    return proxy;
}
std::pair<double, double> ScreenMotionClip::dynamicTiltDelta(CompositionPoint focus) {
    const double cx = std::clamp(std::isfinite(focus.x) ? focus.x : 0.5, 0.0, 1.0);
    const double cy = std::clamp(std::isfinite(focus.y) ? focus.y : 0.5, 0.0, 1.0);
    return {(cy - 0.5) * 12.0, -(cx - 0.5) * 16.0};
}
ScreenMotionState ScreenMotionClip::resolvedTarget(std::optional<CompositionPoint> automaticFocus) const {
    if (origin != ZoomOrigin::automatic)
        return target;
    const auto f = automaticFocus.value_or(target.position);
    const CompositionPoint clamped{std::clamp(std::isfinite(f.x) ? f.x : 0.5, 0.0, 1.0),
                                   std::clamp(std::isfinite(f.y) ? f.y : 0.5, 0.0, 1.0)};
    ScreenMotionState s = target;
    s.position = clamped;
    if (dynamicTilt) {
        const auto [dx, dy] = dynamicTiltDelta(clamped);
        s.rotationX = std::clamp(s.rotationX + dx, -35.0, 35.0);
        s.rotationY = std::clamp(s.rotationY + dy, -45.0, 45.0);
    }
    return s;
}
QJsonObject ScreenMotionClip::encode() const {
    QJsonObject o{{"id", id}, {"timing", timing.encode()}, {"target", target.encode()}};
    if (groupID)
        o["groupID"] = *groupID;
    if (focusEffect)
        o["focusEffect"] = focusEffect->encode();
    if (lens && lensComponents != LensComponents::none) {
        o["lens"] = lens->encode();
        if (lensComponents != LensComponents::appearance)
            o["lensComponents"] = qint64(lensComponents);
    }
    if (origin == ZoomOrigin::automatic)
        o["origin"] = QStringLiteral("automatic");
    if (dynamicTilt)
        o["dynamicTilt"] = true;
    if (paceMode == MotionPaceMode::slowPush)
        o["paceMode"] = QStringLiteral("缓缓推进");
    return o;
}
CameraLayoutMode CameraLayoutMode::decode(const QJsonObject &o) {
    const auto kind = requiredString(o, "kind");
    if (kind == "fullscreen")
        return {true};
    if (kind != "shape")
        fail("layout.kind");
    const auto shape = requiredString(o, "shape");
    return {false, CameraStyle::decode({{"shape", shape}}).shape};
}
QJsonObject CameraLayoutMode::encode() const {
    if (fullscreen)
        return {{"kind", "fullscreen"}};
    CameraStyle c;
    c.shape = shape;
    return {{"kind", "shape"}, {"shape", c.encode()["shape"]}};
}
CameraMotionState CameraMotionState::decode(const QJsonObject &o) {
    return {CameraLayoutMode::decode(requiredObject(o, "layout")), requiredPoint(o, "position"),
            requiredNumber(o, "size"), requiredNumber(o, "roundness"),
            requiredNumber(o, "opacity")};
}
QJsonObject CameraMotionState::encode() const {
    return {{"layout", layout.encode()},
            {"position", encodePoint(position)},
            {"size", size},
            {"roundness", roundness},
            {"opacity", opacity}};
}
CameraMotionClip CameraMotionClip::decode(const QJsonObject &o) {
    return {uuid(o, "id"), TransitionTiming::decode(requiredObject(o, "timing")),
            CameraMotionState::decode(requiredObject(o, "target")), optionalUUID(o, "groupID")};
}
QJsonObject CameraMotionClip::encode() const {
    QJsonObject o{{"id", id}, {"timing", timing.encode()}, {"target", target.encode()}};
    if (groupID)
        o["groupID"] = *groupID;
    return o;
}
NormalizedOverlayRect NormalizedOverlayRect::clamped() const {
    auto safe = [](double v, double fallback) { return std::isfinite(v) ? v : fallback; };
    const double w = std::clamp(safe(width, .30), .01, 1.0),
                 h = std::clamp(safe(height, .22), .01, 1.0);
    return {std::clamp(safe(x, .35), 0.0, 1 - w), std::clamp(safe(y, .39), 0.0, 1 - h), w, h};
}
NormalizedOverlayRect NormalizedOverlayRect::decode(const QJsonObject &o) {
    return {requiredNumber(o, "x"), requiredNumber(o, "y"), requiredNumber(o, "width"),
            requiredNumber(o, "height")};
}
QJsonObject NormalizedOverlayRect::encode() const {
    return {{"x", x}, {"y", y}, {"width", width}, {"height", height}};
}
OverlayTiming OverlayTiming::decode(const QJsonObject &o) {
    return {requiredNumber(o, "startTime"), requiredNumber(o, "duration")};
}
QJsonObject OverlayTiming::encode() const {
    return {{"startTime", startTime}, {"duration", duration}};
}
MosaicClip MosaicClip::decode(const QJsonObject &o) {
    MosaicClip c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.sourceRect = NormalizedOverlayRect::decode(requiredObject(o, "sourceRect"));
    c.cornerRadius = requiredNumber(o, "cornerRadius");
    c.style = requiredString(o, "style") == "spotlight" ? MosaicEffectStyle::spotlight
                                                        : MosaicEffectStyle::blur;
    c.intensity = requiredNumber(o, "intensity");
    c.spotlightDimming = number(o, "spotlightDimming", .22);
    c.transitionStyle =
        enumeration(o, "transitionStyle", transitions,
                    c.style == MosaicEffectStyle::spotlight ? MosaicTransitionStyle::smooth
                                                            : MosaicTransitionStyle::none);
    c.transitionInDuration = number(o, "transitionInDuration", .3);
    c.transitionOutDuration = number(o, "transitionOutDuration", .3);
    return c;
}
QJsonObject MosaicClip::encode() const {
    return {{"id", id},
            {"timing", timing.encode()},
            {"sourceRect", sourceRect.encode()},
            {"cornerRadius", cornerRadius},
            {"style", style == MosaicEffectStyle::spotlight ? "spotlight" : "blur"},
            {"intensity", intensity},
            {"spotlightDimming", spotlightDimming},
            {"transitionStyle", label(transitionStyle, transitions)},
            {"transitionInDuration", transitionInDuration},
            {"transitionOutDuration", transitionOutDuration}};
}
StickerAnimationPreset automaticStickerExit(StickerAnimationPreset a) {
    switch (a) {
    case StickerAnimationPreset::slideLeft:
        return StickerAnimationPreset::slideRight;
    case StickerAnimationPreset::slideRight:
        return StickerAnimationPreset::slideLeft;
    case StickerAnimationPreset::slideUp:
        return StickerAnimationPreset::slideDown;
    case StickerAnimationPreset::slideDown:
        return StickerAnimationPreset::slideUp;
    case StickerAnimationPreset::slideTopLeft:
        return StickerAnimationPreset::slideBottomRight;
    case StickerAnimationPreset::slideTopRight:
        return StickerAnimationPreset::slideBottomLeft;
    case StickerAnimationPreset::slideBottomLeft:
        return StickerAnimationPreset::slideTopRight;
    case StickerAnimationPreset::slideBottomRight:
        return StickerAnimationPreset::slideTopLeft;
    default:
        return a;
    }
}
EditableTitleSpec EditableTitleSpec::decode(const QJsonObject &o) {
    EditableTitleSpec s;
    s.text = string(o, "text", s.text);
    s.subtitle = string(o, "subtitle", QString());
    s.preset = string(o, "preset", s.preset);
    s.fontFamily = string(o, "fontFamily", QString());
    s.fontWeight = int(std::clamp<qint64>(integer(o, "fontWeight", s.fontWeight), 100, 900));
    if (present(o, "textColor")) {
        if (const auto c = HexColor::parse(string(o, "textColor"))) s.textColor = *c;
    }
    if (present(o, "accentColor")) {
        if (const auto c = HexColor::parse(string(o, "accentColor"))) s.accentColor = *c;
    }
    if (present(o, "backgroundColor")) {
        if (const auto c = HexColor::parse(string(o, "backgroundColor"))) s.backgroundColor = *c;
    }
    s.backgroundOpacity = std::clamp(number(o, "backgroundOpacity", s.backgroundOpacity), 0.0, 1.0);
    s.alignment = string(o, "alignment", s.alignment);
    if (s.alignment != QLatin1String("left") && s.alignment != QLatin1String("right"))
        s.alignment = QStringLiteral("center");
    s.glyphShadowEnabled = boolean(o, "glyphShadowEnabled", s.glyphShadowEnabled);
    if (present(o, "glyphShadowColor")) {
        if (const auto c = HexColor::parse(string(o, "glyphShadowColor"))) s.glyphShadowColor = *c;
    }
    s.glyphShadowRadius = std::clamp(number(o, "glyphShadowRadius", s.glyphShadowRadius), 0.0, 96.0);
    s.glyphShadowOffsetX = std::clamp(number(o, "glyphShadowOffsetX", s.glyphShadowOffsetX), -64.0, 64.0);
    s.glyphShadowOffsetY = std::clamp(number(o, "glyphShadowOffsetY", s.glyphShadowOffsetY), -64.0, 64.0);
    s.glyphShadowOpacity = std::clamp(number(o, "glyphShadowOpacity", s.glyphShadowOpacity), 0.0, 1.0);
    return s;
}
QJsonObject EditableTitleSpec::encode() const {
    QJsonObject o{{"text", text},
                  {"preset", preset},
                  {"fontWeight", fontWeight},
                  {"textColor", textColor.hexString()},
                  {"accentColor", accentColor.hexString()},
                  {"backgroundColor", backgroundColor.hexString()},
                  {"backgroundOpacity", backgroundOpacity},
                  {"alignment", alignment},
                  {"glyphShadowEnabled", glyphShadowEnabled},
                  {"glyphShadowColor", glyphShadowColor.hexString()},
                  {"glyphShadowRadius", glyphShadowRadius},
                  {"glyphShadowOffsetX", glyphShadowOffsetX},
                  {"glyphShadowOffsetY", glyphShadowOffsetY},
                  {"glyphShadowOpacity", glyphShadowOpacity}};
    if (!subtitle.isEmpty())
        o["subtitle"] = subtitle;
    if (!fontFamily.isEmpty())
        o["fontFamily"] = fontFamily;
    return o;
}
StickerClip StickerClip::decode(const QJsonObject &o) {
    StickerClip c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.relativePath = requiredString(o, "relativePath");
    c.position = requiredPoint(o, "position");
    c.width = requiredNumber(o, "width");
    c.rotationDegrees = requiredNumber(o, "rotationDegrees");
    c.opacity = requiredNumber(o, "opacity");
    c.cornerRadius = requiredNumber(o, "cornerRadius");
    c.borderWidth = requiredNumber(o, "borderWidth");
    const auto color = HexColor::parse(requiredString(o, "borderColor"));
    if (!color)
        fail("borderColor");
    c.borderColor = *color;
    c.shadowOpacity = requiredNumber(o, "shadowOpacity");
    c.shadowRadius = requiredNumber(o, "shadowRadius");
    c.shadowOffsetX = requiredNumber(o, "shadowOffsetX");
    c.shadowOffsetY = requiredNumber(o, "shadowOffsetY");
    c.animation = static_cast<StickerAnimationPreset>(
        choice(requiredString(o, "animation"), animations, "animation"));
    c.animationCurve = enumeration(o, "animationCurve", curves, ElementMotionCurve::swift);
    if (present(o, "exitAnimation"))
        c.exitAnimation = enumeration(o, "exitAnimation", animations, StickerAnimationPreset::none);
    c.enterDuration = requiredNumber(o, "enterDuration");
    c.exitDuration = requiredNumber(o, "exitDuration");
    c.backdropBlur = requiredNumber(o, "backdropBlur");
    c.backdropBlurIncludesCamera = boolean(o, "backdropBlurIncludesCamera", false);
    c.hidesScreen = boolean(o, "hidesScreen", false);
    c.hidesCamera = boolean(o, "hidesCamera", false);
    c.layerIndex = requiredInteger(o, "layerIndex");
    c.aboveCamera = boolean(o, "aboveCamera", true);
    if (present(o, "titleSpec") && o.value("titleSpec").isObject())
        c.titleSpec = EditableTitleSpec::decode(o.value("titleSpec").toObject());
    return c;
}
QJsonObject StickerClip::encode() const {
    QJsonObject o{{"id", id},
                  {"timing", timing.encode()},
                  {"relativePath", relativePath},
                  {"position", encodePoint(position)},
                  {"width", width},
                  {"rotationDegrees", rotationDegrees},
                  {"opacity", opacity},
                  {"cornerRadius", cornerRadius},
                  {"borderWidth", borderWidth},
                  {"borderColor", borderColor.hexString()},
                  {"shadowOpacity", shadowOpacity},
                  {"shadowRadius", shadowRadius},
                  {"shadowOffsetX", shadowOffsetX},
                  {"shadowOffsetY", shadowOffsetY},
                  {"animation", label(animation, animations)},
                  {"animationCurve", label(animationCurve, curves)},
                  {"enterDuration", enterDuration},
                  {"exitDuration", exitDuration},
                  {"backdropBlur", backdropBlur},
                  {"backdropBlurIncludesCamera", backdropBlurIncludesCamera},
                  {"hidesScreen", hidesScreen},
                  {"hidesCamera", hidesCamera},
                  {"layerIndex", layerIndex}};
    if (!aboveCamera)
        o["aboveCamera"] = false;
    if (exitAnimation)
        o["exitAnimation"] = label(*exitAnimation, animations);
    if (titleSpec)
        o["titleSpec"] = titleSpec->encode();
    return o;
}
AudioClip AudioClip::decode(const QJsonObject &o) {
    AudioClip c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.sourcePath = requiredString(o, "sourcePath");
    c.sourceStart = std::max(number(o, "sourceStart", 0), 0.0);
    const double rate = number(o, "playbackRate", 1);
    c.playbackRate = (std::isfinite(rate) && rate > 0) ? rate : 1.0;
    c.volume = std::clamp(number(o, "volume", 1), 0.0, 2.0);
    c.isMuted = boolean(o, "isMuted", false);
    c.fadeIn = std::max(number(o, "fadeIn", 0), 0.0);
    c.fadeOut = std::max(number(o, "fadeOut", 0), 0.0);
    c.name = string(o, "name");
    c.role = string(o, "role");
    c.lane = int(std::max<qint64>(integer(o, "lane", 0), 0));
    c.ducksUnderSpeech = boolean(o, "ducksUnderSpeech", false);
    if (present(o, "videoOrigin"))
        c.videoOrigin = VideoAudioOrigin::decode(object(o, "videoOrigin"));
    return c;
}
QJsonObject AudioClip::encode() const {
    QJsonObject o{{"id", id},
                  {"timing", timing.encode()},
                  {"sourcePath", sourcePath},
                  {"sourceStart", sourceStart},
                  {"playbackRate", playbackRate},
                  {"volume", volume},
                  {"isMuted", isMuted},
                  {"fadeIn", fadeIn},
                  {"fadeOut", fadeOut},
                  {"lane", lane}};
    if (!name.isEmpty())
        o["name"] = name;
    if (!role.isEmpty())
        o["role"] = role;
    if (ducksUnderSpeech)
        o["ducksUnderSpeech"] = true;
    if (videoOrigin)
        o["videoOrigin"] = videoOrigin->encode();
    return o;
}
VideoClip VideoClip::decode(const QJsonObject &o) {
    VideoClip c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.sourcePath = requiredString(o, "sourcePath");
    c.sourceStart = std::max(number(o, "sourceStart", 0), 0.0);
    const double rate = number(o, "playbackRate", 1);
    c.playbackRate = (std::isfinite(rate) && rate > 0) ? rate : 1.0;
    c.volume = std::clamp(number(o, "volume", 1), 0.0, 2.0);
    c.isMuted = boolean(o, "isMuted", false);
    if (present(o, "position"))
        c.position = requiredPoint(o, "position");
    c.width = number(o, "width", .42);
    c.opacity = number(o, "opacity", 1);
    c.cornerRadius = number(o, "cornerRadius", 18);
    c.rotationDegrees = number(o, "rotationDegrees", 0);
    c.aboveCamera = boolean(o, "aboveCamera", true);
    c.layerIndex = integer(o, "layerIndex", 0);
    c.name = string(o, "name");
    if (present(o, "videoAudio"))
        c.videoAudio = VideoAudioAttachment::decode(object(o, "videoAudio"));
    c.isFreezeFrame = boolean(o, "isFreezeFrame", false);
    if (present(o, "mediaRotation"))
        c.mediaRotation = MediaRotation::decodeOptional(object(o, "mediaRotation"));
    return c;
}
QJsonObject VideoClip::encode() const {
    QJsonObject o{{"id", id},
                  {"timing", timing.encode()},
                  {"sourcePath", sourcePath},
                  {"sourceStart", sourceStart},
                  {"playbackRate", playbackRate},
                  {"volume", volume},
                  {"isMuted", isMuted},
                  {"position", encodePoint(position)},
                  {"width", width},
                  {"opacity", opacity},
                  {"cornerRadius", cornerRadius},
                  {"rotationDegrees", rotationDegrees},
                  {"aboveCamera", aboveCamera},
                  {"layerIndex", layerIndex}};
    if (!name.isEmpty())
        o["name"] = name;
    if (videoAudio)
        o["videoAudio"] = videoAudio->encode();
    if (isFreezeFrame)
        o["isFreezeFrame"] = true;
    if (mediaRotation && !mediaRotation->isIdentity())
        o["mediaRotation"] = mediaRotation->encode();
    return o;
}
ProjectMediaAsset ProjectMediaAsset::decode(const QJsonObject &o) {
    ProjectMediaAsset a;
    a.id = uuid(o, "id");
    a.name = string(o, "name");
    a.relativePath = requiredString(o, "relativePath");
    const auto k = string(o, "kind", "video");
    if (k == "audio")
        a.kind = Kind::audio;
    else if (k == "image")
        a.kind = Kind::image;
    else
        a.kind = Kind::video;
    a.duration = std::max(number(o, "duration", 0), 0.0);
    a.width = int(std::max<qint64>(integer(o, "width", 0), 0));
    a.height = int(std::max<qint64>(integer(o, "height", 0), 0));
    if (present(o, "folderId")) {
        const QString fid = string(o, "folderId").trimmed();
        if (!fid.isEmpty())
            a.folderId = fid;
    }
    return a;
}
QJsonObject ProjectMediaAsset::encode() const {
    const QString k = kind == Kind::audio ? "audio" : (kind == Kind::image ? "image" : "video");
    QJsonObject o{{"id", id},
                  {"name", name},
                  {"relativePath", relativePath},
                  {"kind", k},
                  {"duration", duration}};
    if (width > 0)
        o["width"] = width;
    if (height > 0)
        o["height"] = height;
    if (folderId && !folderId->trimmed().isEmpty())
        o["folderId"] = folderId->trimmed();
    return o;
}
MediaFolder MediaFolder::decode(const QJsonObject &o) {
    MediaFolder f;
    f.id = present(o, "id") ? uuid(o, "id")
                            : QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    f.name = string(o, "name").trimmed();
    return f;
}
QJsonObject MediaFolder::encode() const {
    return QJsonObject{{"id", id}, {"name", name}};
}
namespace {
const QStringList subtitleFonts{"system", "rounded", "serif", "mono"};
const QStringList subtitleEntrances{"none", "fade", "rise", "pop", "typewriter"};
const QStringList subtitlePositions{"bottom", "center", "top"};
const QStringList animationTemplates{"lowerThird", "headline", "calloutBadge", "stepCounter",
                                     "quoteCard", "customHtml"};
const QStringList segmentTransitionKinds{"none", "smoothSettle", "dipToBlack"};
double lerp(double a, double b, double t) {
    return a + (b - a) * t;
}
} // namespace
SubtitleStyle SubtitleStyle::decode(const QJsonObject &o) {
    SubtitleStyle s;
    s.fontScale = std::clamp(number(o, "fontScale", s.fontScale), .015, .12);
    s.bottomMargin = std::clamp(number(o, "bottomMargin", s.bottomMargin), .01, .45);
    if (present(o, "textColor")) {
        if (const auto c = HexColor::parse(string(o, "textColor")))
            s.textColor = *c;
    }
    if (present(o, "backgroundColor")) {
        if (const auto c = HexColor::parse(string(o, "backgroundColor")))
            s.backgroundColor = *c;
    }
    s.backgroundOpacity = std::clamp(number(o, "backgroundOpacity", s.backgroundOpacity), 0.0, 1.0);
    if (present(o, "strokeColor")) {
        if (const auto c = HexColor::parse(string(o, "strokeColor")))
            s.strokeColor = *c;
    }
    s.strokeWidth = std::clamp(number(o, "strokeWidth", s.strokeWidth), 0.0, 8.0);
    s.position = enumeration(o, "position", subtitlePositions, SubtitlePosition::bottom);
    s.font = enumeration(o, "font", subtitleFonts, SubtitleFont::system);
    s.bold = boolean(o, "bold", true);
    s.showsSecondary = boolean(o, "showsSecondary", true);
    s.entrance = enumeration(o, "entrance", subtitleEntrances, SubtitleEntrance::fade);
    return s;
}
QJsonObject SubtitleStyle::encode() const {
    return {{"fontScale", fontScale},
            {"bottomMargin", bottomMargin},
            {"textColor", textColor.hexString()},
            {"backgroundColor", backgroundColor.hexString()},
            {"backgroundOpacity", backgroundOpacity},
            {"strokeColor", strokeColor.hexString()},
            {"strokeWidth", strokeWidth},
            {"position", label(position, subtitlePositions)},
            {"font", label(font, subtitleFonts)},
            {"bold", bold},
            {"showsSecondary", showsSecondary},
            {"entrance", label(entrance, subtitleEntrances)}};
}
SubtitleCue SubtitleCue::decode(const QJsonObject &o) {
    SubtitleCue c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.text = string(o, "text");
    if (present(o, "secondaryText")) {
        const auto sec = string(o, "secondaryText");
        if (!sec.isEmpty())
            c.secondaryText = sec;
    }
    if (present(o, "manuallyEdited"))
        c.manuallyEdited = boolean(o, "manuallyEdited", false);
    return c;
}
QJsonObject SubtitleCue::encode() const {
    QJsonObject o{{"id", id}, {"timing", timing.encode()}, {"text", text}};
    if (secondaryText && !secondaryText->isEmpty())
        o["secondaryText"] = *secondaryText;
    if (manuallyEdited)
        o["manuallyEdited"] = true;
    return o;
}
AnimationClip AnimationClip::decode(const QJsonObject &o) {
    AnimationClip c;
    c.id = uuid(o, "id");
    c.timing = OverlayTiming::decode(requiredObject(o, "timing"));
    c.templateKind = enumeration(o, "templateKind", animationTemplates, AnimationTemplate::lowerThird);
    c.title = string(o, "title", "重点标注");
    c.subtitle = string(o, "subtitle");
    c.badgeText = string(o, "badgeText", "01");
    c.htmlSource = string(o, "htmlSource");
    if (present(o, "position"))
        c.position = requiredPoint(o, "position");
    c.width = std::clamp(number(o, "width", .44), .12, 1.2);
    c.opacity = std::clamp(number(o, "opacity", 1.0), 0.0, 1.0);
    c.rotationDegrees = std::clamp(number(o, "rotationDegrees", 0.0), -1080.0, 1080.0);
    if (present(o, "accentColor"))
        if (const auto col = HexColor::parse(string(o, "accentColor")))
            c.accentColor = *col;
    if (present(o, "backgroundColor"))
        if (const auto col = HexColor::parse(string(o, "backgroundColor")))
            c.backgroundColor = *col;
    if (present(o, "textColor"))
        if (const auto col = HexColor::parse(string(o, "textColor")))
            c.textColor = *col;
    c.backgroundOpacity = std::clamp(number(o, "backgroundOpacity", .88), 0.0, 1.0);
    c.enterDuration = std::clamp(number(o, "enterDuration", .45), 0.0, 3.0);
    c.exitDuration = std::clamp(number(o, "exitDuration", .30), 0.0, 3.0);
    c.aboveCamera = boolean(o, "aboveCamera", true);
    c.layerIndex = integer(o, "layerIndex", 0);
    c.timeOffset = std::max(number(o, "timeOffset", 0.0), 0.0);
    const double rate = number(o, "playbackRate", 1.0);
    c.playbackRate = (std::isfinite(rate) && rate > 0) ? rate : 1.0;
    c.sourcePath = string(o, "sourcePath");
    return c;
}
QJsonObject AnimationClip::encode() const {
    QJsonObject o{{"id", id},
                  {"timing", timing.encode()},
                  {"templateKind", label(templateKind, animationTemplates)},
                  {"title", title},
                  {"position", encodePoint(position)},
                  {"width", width},
                  {"opacity", opacity},
                  {"rotationDegrees", rotationDegrees},
                  {"accentColor", accentColor.hexString()},
                  {"backgroundColor", backgroundColor.hexString()},
                  {"textColor", textColor.hexString()},
                  {"backgroundOpacity", backgroundOpacity},
                  {"enterDuration", enterDuration},
                  {"exitDuration", exitDuration},
                  {"aboveCamera", aboveCamera},
                  {"layerIndex", layerIndex},
                  {"timeOffset", timeOffset},
                  {"playbackRate", playbackRate}};
    if (!subtitle.isEmpty())
        o["subtitle"] = subtitle;
    if (!badgeText.isEmpty())
        o["badgeText"] = badgeText;
    if (!htmlSource.isEmpty())
        o["htmlSource"] = htmlSource;
    if (!sourcePath.isEmpty())
        o["sourcePath"] = sourcePath;
    return o;
}
SegmentTransition SegmentTransition::decode(const QJsonObject &o) {
    SegmentTransition t;
    t.kind = enumeration(o, "kind", segmentTransitionKinds, SegmentTransitionKind::smoothSettle);
    t.duration = std::clamp(number(o, "duration", .24), .05, 2.0);
    return t;
}
QJsonObject SegmentTransition::encode() const {
    return {{"kind", label(kind, segmentTransitionKinds)}, {"duration", duration}};
}
SegmentSceneStyle SegmentSceneStyle::capture(const CanvasStyle &canvas, const CameraStyle &camera,
                                             const CursorStyle &cursor, const MotionStyle &motion,
                                             std::optional<QString> presetName) {
    SegmentSceneStyle s;
    s.canvas = canvas;
    s.canvas.crop = NormalizedCrop{};
    s.camera = camera;
    s.cursor = cursor;
    s.motion = motion;
    s.presetName = std::move(presetName);
    return s;
}
void SegmentSceneStyle::applyTo(CanvasStyle &outCanvas, CameraStyle &outCamera,
                                CursorStyle &outCursor, MotionStyle &outMotion) const {
    const auto aspect = outCanvas.aspectRatio;
    const double customW = outCanvas.customWidth;
    const double customH = outCanvas.customHeight;
    const auto crop = outCanvas.crop;
    outCanvas = canvas;
    outCanvas.aspectRatio = aspect;
    outCanvas.customWidth = customW;
    outCanvas.customHeight = customH;
    outCanvas.crop = crop;
    outCamera = camera;
    outCursor = cursor;
    outMotion = motion;
}
SegmentSceneStyle SegmentSceneStyle::decode(const QJsonObject &o) {
    SegmentSceneStyle s;
    if (present(o, "canvas"))
        s.canvas = CanvasStyle::decode(object(o, "canvas"));
    s.canvas.crop = NormalizedCrop{};
    if (present(o, "camera"))
        s.camera = CameraStyle::decode(object(o, "camera"));
    if (present(o, "cursor"))
        s.cursor = CursorStyle::decode(object(o, "cursor"));
    if (present(o, "motion"))
        s.motion = MotionStyle::decode(object(o, "motion"));
    if (present(o, "presetName")) {
        const auto name = string(o, "presetName");
        if (!name.isEmpty())
            s.presetName = name;
    }
    return s;
}
QJsonObject SegmentSceneStyle::encode() const {
    QJsonObject o{{"canvas", canvas.encode()},
                  {"camera", camera.encode()},
                  {"cursor", cursor.encode()},
                  {"motion", motion.encode()}};
    if (presetName && !presetName->isEmpty())
        o["presetName"] = *presetName;
    return o;
}
HexColor mixHexColor(HexColor a, HexColor b, double t) {
    const double clamped = std::clamp(std::isfinite(t) ? t : 1.0, 0.0, 1.0);
    auto channel = [clamped](quint32 x, quint32 y, int shift) -> quint32 {
        const double ca = double((x >> shift) & 0xFFu);
        const double cb = double((y >> shift) & 0xFFu);
        return quint32(std::clamp(int(std::lround(ca + (cb - ca) * clamped)), 0, 255)) << shift;
    };
    return HexColor{channel(a.rgb24, b.rgb24, 16) | channel(a.rgb24, b.rgb24, 8) |
                    channel(a.rgb24, b.rgb24, 0)};
}
double smoothstepTransition(double elapsed, double duration) {
    if (!std::isfinite(duration) || duration <= 1e-6)
        return 1.0;
    const double x = std::clamp(std::isfinite(elapsed) ? elapsed / duration : 1.0, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}
CanvasStyle blendCanvasStyle(const CanvasStyle &from, const CanvasStyle &to, double t) {
    const double u = std::clamp(std::isfinite(t) ? t : 1.0, 0.0, 1.0);
    CanvasStyle out = to;
    out.padding = lerp(from.padding, to.padding, u);
    out.contentScale = lerp(from.contentScale, to.contentScale, u);
    out.contentPosition = {lerp(from.contentPosition.x, to.contentPosition.x, u),
                           lerp(from.contentPosition.y, to.contentPosition.y, u)};
    out.cornerRadius = lerp(from.cornerRadius, to.cornerRadius, u);
    out.borderWidth = lerp(from.borderWidth, to.borderWidth, u);
    out.borderColor = mixHexColor(from.borderColor, to.borderColor, u);
    out.shadowStrength = lerp(from.shadowStrength, to.shadowStrength, u);
    out.backgroundBlur = lerp(from.backgroundBlur, to.backgroundBlur, u);
    out.insetOpacity = lerp(from.insetOpacity, to.insetOpacity, u);
    out.patternScale = lerp(from.patternScale, to.patternScale, u);
    out.patternOpacity = lerp(from.patternOpacity, to.patternOpacity, u);
    out.lens = RecordingLens::blend(from.lens, to.lens, u);
    out.pictureColor = PictureColor::blend(from.pictureColor, to.pictureColor, u);
    if (from.screenFrame == to.screenFrame) {
        out.screenFrameScale = lerp(from.screenFrameScale, to.screenFrameScale, u);
        out.screenFrameToolbarScale =
            lerp(from.screenFrameToolbarScale, to.screenFrameToolbarScale, u);
    }
    return out;
}
CameraStyle blendCameraStyle(const CameraStyle &from, const CameraStyle &to, double t) {
    const double u = std::clamp(std::isfinite(t) ? t : 1.0, 0.0, 1.0);
    CameraStyle out = to;
    out.position = {lerp(from.position.x, to.position.x, u),
                    lerp(from.position.y, to.position.y, u)};
    out.size = lerp(from.size, to.size, u);
    out.borderWidth = lerp(from.borderWidth, to.borderWidth, u);
    out.shadowStrength = lerp(from.shadowStrength, to.shadowStrength, u);
    out.roundness = lerp(from.roundness, to.roundness, u);
    out.scaleDuringZoom = lerp(from.scaleDuringZoom, to.scaleDuringZoom, u);
    out.contentPosition = {lerp(from.contentPosition.x, to.contentPosition.x, u),
                           lerp(from.contentPosition.y, to.contentPosition.y, u)};
    out.contentScale = lerp(from.contentScale, to.contentScale, u);
    out.beauty.smoothing = lerp(from.beauty.smoothing, to.beauty.smoothing, u);
    out.beauty.whitening = lerp(from.beauty.whitening, to.beauty.whitening, u);
    return out;
}
bool ProjectTimeline::isPrimarySegmentAudioDetached(const QString &segmentId) const {
    const auto it = primarySegmentAudioOverrides.constFind(segmentId);
    return it != primarySegmentAudioOverrides.cend() && it->videoAudio &&
           it->videoAudio->isDetached();
}
QString ProjectTimeline::detachedGroupForPrimarySegment(const QString &segmentId) const {
    const auto it = primarySegmentAudioOverrides.constFind(segmentId);
    if (it != primarySegmentAudioOverrides.cend() && it->videoAudio && it->videoAudio->isDetached())
        return it->videoAudio->group;
    return {};
}
QString ProjectTimeline::detachPrimarySegmentAudio(const QString &segmentId, const TimelineMap &map,
                                                   QVector<AudioClip> clips) {
    if (clips.isEmpty() || isPrimarySegmentAudioDetached(segmentId))
        return {};
    const ResolvedSegment *owner = nullptr;
    for (const auto &seg : map.segments()) {
        if (seg.id == segmentId) {
            owner = &seg;
            break;
        }
    }
    if (!owner)
        return {};
    const QString groupId = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString firstId;
    for (int i = 0; i < clips.size(); ++i) {
        auto &clip = clips[i];
        if (clip.id.isEmpty())
            clip.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        if (firstId.isEmpty())
            firstId = clip.id;
        VideoAudioOrigin origin = clip.videoOrigin.value_or(VideoAudioOrigin{});
        origin.group = groupId;
        origin.isRecordingSound = !owner->isExternalMedia();
        origin.videoRateAtDetach = owner->playbackRate;
        clip.videoOrigin = origin;
        if (clip.lane < i)
            clip.lane = i;
        audioClips.push_back(clip);
    }
    auto &ov = primarySegmentAudioOverrides[segmentId];
    ov.videoAudio = VideoAudioAttachment{VideoAudioAttachment::Mode::detached, groupId, {}};
    return firstId;
}
bool ProjectTimeline::reattachVideoAudio(const QString &groupId) {
    if (groupId.isEmpty())
        return false;
    bool foundOwner = false;
    for (auto it = primarySegmentAudioOverrides.begin();
         it != primarySegmentAudioOverrides.end();) {
        if (it->videoAudio && it->videoAudio->isDetached() && it->videoAudio->group == groupId) {
            it->videoAudio.reset();
            foundOwner = true;
            if (it->isEmpty()) {
                it = primarySegmentAudioOverrides.erase(it);
                continue;
            }
        }
        ++it;
    }
    for (auto &vc : videoClips) {
        if (vc.videoAudio && vc.videoAudio->isDetached() && vc.videoAudio->group == groupId) {
            vc.videoAudio.reset();
            foundOwner = true;
        }
    }
    if (!foundOwner)
        return false;
    audioClips.erase(std::remove_if(audioClips.begin(), audioClips.end(),
                                    [&](const AudioClip &c) {
                                        return c.videoOrigin && c.videoOrigin->group == groupId;
                                    }),
                     audioClips.end());
    return true;
}
ProjectTimeline ProjectTimeline::decode(const QJsonObject &o) {
    ProjectTimeline t;
    if (present(o, "sourceSequence"))
        t.sourceSequence = SourceSequence::decode(object(o, "sourceSequence"));
    // Swift Dictionary<UUID, Value> encodes alternating keys and values, not a JSON object.
    const auto overrides = array(o, "primarySegmentAudioOverrides");
    if (overrides.size() % 2)
        fail("primarySegmentAudioOverrides");
    for (qsizetype i = 0; i < overrides.size(); i += 2) {
        if (!overrides[i].isString() || !overrides[i + 1].isObject())
            fail("primarySegmentAudioOverrides");
        const auto id = uuid({{"id", overrides[i]}}, "id");
        t.primarySegmentAudioOverrides[id] =
            PrimarySegmentAudioOverrides::decode(overrides[i + 1].toObject());
    }
    t.zoomClips = decodeClips<ZoomClip>(o, "zoomClips");
    t.screenMotionClips = decodeClips<ScreenMotionClip>(o, "screenMotionClips");
    t.cameraMotionClips = decodeClips<CameraMotionClip>(o, "cameraMotionClips");
    t.mosaicClips = decodeClips<MosaicClip>(o, "mosaicClips");
    t.stickerClips = decodeClips<StickerClip>(o, "stickerClips");
    t.audioClips = decodeClips<AudioClip>(o, "audioClips");
    t.videoClips = decodeClips<VideoClip>(o, "videoClips");
    t.mediaFolders = decodeClips<MediaFolder>(o, "mediaFolders");
    t.mediaAssets = decodeClips<ProjectMediaAsset>(o, "mediaAssets");
    t.subtitleCues = decodeClips<SubtitleCue>(o, "subtitleCues");
    if (present(o, "subtitleStyle"))
        t.subtitleStyle = SubtitleStyle::decode(object(o, "subtitleStyle"));
    t.animationClips = decodeClips<AnimationClip>(o, "animationClips");
    t.screenEffectClips = decodeClips<ScreenEffectClip>(o, "screenEffectClips");
    if (present(o, "keyboardHintEdits") && o.value("keyboardHintEdits").isObject())
        t.keyboardHintEdits = KeyboardHintEdits::decode(o.value("keyboardHintEdits").toObject());
    if (present(o, "segmentSceneStyles")) {
        const auto styles = object(o, "segmentSceneStyles");
        for (auto it = styles.constBegin(); it != styles.constEnd(); ++it) {
            if (!it.value().isObject())
                fail("segmentSceneStyles");
            t.segmentSceneStyles[it.key().toUpper()] =
                SegmentSceneStyle::decode(it.value().toObject());
        }
    }
    if (present(o, "segmentTransitions")) {
        const auto trans = object(o, "segmentTransitions");
        for (auto it = trans.constBegin(); it != trans.constEnd(); ++it) {
            if (!it.value().isObject())
                fail("segmentTransitions");
            t.segmentTransitions[it.key().toUpper()] =
                SegmentTransition::decode(it.value().toObject());
        }
    }
    if (present(o, "trackLocks"))
        t.trackLocks = TimelineTrackLocks::decode(object(o, "trackLocks"));
    return t;
}
bool TimelineTrackLocks::isLocked(const QString &track) const {
    if (track == QLatin1String("primary")) return primary;
    if (track == QLatin1String("zoom")) return zoom;
    if (track == QLatin1String("screenMotion")) return screenMotion;
    if (track == QLatin1String("cameraMotion")) return cameraMotion;
    if (track == QLatin1String("overlays") || track == QLatin1String("overlay")) return overlays;
    if (track == QLatin1String("audio")) return audio;
    if (track == QLatin1String("subtitles") || track == QLatin1String("subtitle")) return subtitles;
    return false;
}
void TimelineTrackLocks::setLocked(const QString &track, bool locked) {
    if (track == QLatin1String("primary")) primary = locked;
    else if (track == QLatin1String("zoom")) zoom = locked;
    else if (track == QLatin1String("screenMotion")) screenMotion = locked;
    else if (track == QLatin1String("cameraMotion")) cameraMotion = locked;
    else if (track == QLatin1String("overlays") || track == QLatin1String("overlay")) overlays = locked;
    else if (track == QLatin1String("audio")) audio = locked;
    else if (track == QLatin1String("subtitles") || track == QLatin1String("subtitle")) subtitles = locked;
}
TimelineTrackLocks TimelineTrackLocks::decode(const QJsonObject &o) {
    TimelineTrackLocks l;
    l.primary = boolean(o, "primary", false);
    l.zoom = boolean(o, "zoom", false);
    l.screenMotion = boolean(o, "screenMotion", false);
    l.cameraMotion = boolean(o, "cameraMotion", false);
    l.overlays = boolean(o, "overlays", false);
    l.audio = boolean(o, "audio", false);
    l.subtitles = boolean(o, "subtitles", false);
    return l;
}
QJsonObject TimelineTrackLocks::encode() const {
    QJsonObject o;
    if (primary) o["primary"] = true;
    if (zoom) o["zoom"] = true;
    if (screenMotion) o["screenMotion"] = true;
    if (cameraMotion) o["cameraMotion"] = true;
    if (overlays) o["overlays"] = true;
    if (audio) o["audio"] = true;
    if (subtitles) o["subtitles"] = true;
    return o;
}
QJsonObject ProjectTimeline::encode() const {
    QJsonArray overrides;
    for (auto it = primarySegmentAudioOverrides.cbegin(); it != primarySegmentAudioOverrides.cend();
         ++it) {
        overrides.append(it.key());
        overrides.append(it.value().encode());
    }
    QJsonObject o{{"sourceSequence", sourceSequence.encode()},
                  {"primarySegmentAudioOverrides", overrides},
                  {"zoomClips", encodeClips(zoomClips)},
                  {"screenMotionClips", encodeClips(screenMotionClips)},
                  {"cameraMotionClips", encodeClips(cameraMotionClips)},
                  {"mosaicClips", encodeClips(mosaicClips)},
                  {"stickerClips", encodeClips(stickerClips)}};
    if (!audioClips.isEmpty())
        o["audioClips"] = encodeClips(audioClips);
    if (!videoClips.isEmpty())
        o["videoClips"] = encodeClips(videoClips);
    if (!mediaFolders.isEmpty())
        o["mediaFolders"] = encodeClips(mediaFolders);
    if (!mediaAssets.isEmpty())
        o["mediaAssets"] = encodeClips(mediaAssets);
    if (!subtitleCues.isEmpty())
        o["subtitleCues"] = encodeClips(subtitleCues);
    if (subtitleStyle)
        o["subtitleStyle"] = subtitleStyle->encode();
    if (!animationClips.isEmpty())
        o["animationClips"] = encodeClips(animationClips);
    if (!screenEffectClips.isEmpty())
        o["screenEffectClips"] = encodeClips(screenEffectClips);
    if (!keyboardHintEdits.isEmpty())
        o["keyboardHintEdits"] = keyboardHintEdits.encode();
    if (!trackLocks.isEmpty())
        o["trackLocks"] = trackLocks.encode();
    if (!segmentSceneStyles.isEmpty()) {
        QJsonObject styles;
        for (auto it = segmentSceneStyles.cbegin(); it != segmentSceneStyles.cend(); ++it)
            styles[it.key()] = it.value().encode();
        o["segmentSceneStyles"] = styles;
    }
    if (!segmentTransitions.isEmpty()) {
        QJsonObject trans;
        for (auto it = segmentTransitions.cbegin(); it != segmentTransitions.cend(); ++it)
            trans[it.key()] = it.value().encode();
        o["segmentTransitions"] = trans;
    }
    return o;
}
} // namespace dogsc
