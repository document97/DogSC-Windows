// RecorderCore/ProjectTimeline.swift, OverlayTimeline.swift, ScreenMotion.swift,
// CameraMotion.swift persisted objects. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Zoom.h"
#include <QMap>
namespace dogsc {
struct SourceSequence {
    bool operator==(const SourceSequence &) const = default;
    // nullopt means fullRecording; an empty vector remains an authored edited sequence.
    std::optional<QVector<Segment>> segments;
    static SourceSequence decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct TransitionTiming {
    bool operator==(const TransitionTiming &) const = default;
    double startTime = 0, duration = .7, leadInDuration = .7, leadInProgressOffset = 0;
    ZoomEasingPreset easing = ZoomEasingPreset::cubic;
    ZoomBezierCurve customCurve{.65, 0, .35, 1};
    double returnDuration = 0, returnProgressOffset = 0;
    std::optional<double> preferredLeadInDuration, preferredReturnDuration;
    double endTime() const {
        return startTime + duration;
    }
    double leadInEndTime() const {
        return startTime + std::min(leadInDuration, duration);
    }
    double effectEndTime() const {
        return endTime() + returnDuration;
    }
    double requestedLeadInDuration() const {
        return preferredLeadInDuration.value_or(leadInDuration);
    }
    double requestedReturnDuration(double defaultTransition = .7) const;
    void preserveTransitionIntent(double defaultTransition = .7);
    static TransitionTiming decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct VideoAudioOrigin {
    bool operator==(const VideoAudioOrigin &) const = default;
    QString group;
    bool isRecordingSound = false;
    bool normalizesAsVoice = false;
    bool microphone = false;
    double videoTimeAtAudioZero = 0;
    double videoSecondsPerAudioSecond = 1;
    double videoRateAtDetach = 1;
    static VideoAudioOrigin decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct VideoAudioPart {
    bool operator==(const VideoAudioPart &) const = default;
    QString sourcePath;
    double videoStart = 0;
    double videoDuration = 0;
    double sourceStart = 0;
    double playbackRate = 1;
    double volume = 1;
    bool isMuted = false;
    double fadeIn = 0;
    double fadeOut = 0;
    bool isRecordingSound = false;
    bool normalizesAsVoice = false;
    bool microphone = false;
    static VideoAudioPart decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct VideoAudioAttachment {
    enum class Mode { detached, linked };
    bool operator==(const VideoAudioAttachment &) const = default;
    Mode mode = Mode::detached;
    QString group;
    QVector<VideoAudioPart> parts;
    bool isDetached() const {
        return mode == Mode::detached && !group.isEmpty();
    }
    static VideoAudioAttachment decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct PrimarySegmentAudioOverrides {
    bool operator==(const PrimarySegmentAudioOverrides &) const = default;
    std::optional<double> systemVolume, microphoneVolume;
    std::optional<bool> isSystemMuted, isMicrophoneMuted;
    std::optional<VideoAudioAttachment> videoAudio;
    bool isEmpty() const;
    static PrimarySegmentAudioOverrides decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ScreenMotionState {
    bool operator==(const ScreenMotionState &) const = default;
    CompositionPoint position{.5, .5};
    double scale = 1, rotationX = 0, rotationY = 0, rotationZ = 0, perspective = .65;
    static ScreenMotionState decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ScreenMotionClip {
    bool operator==(const ScreenMotionClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    TransitionTiming timing;
    ScreenMotionState target;
    std::optional<QString> groupID;
    std::optional<FocusEffect> focusEffect;
    std::optional<RecordingLens> lens;
    uint32_t lensComponents = 0;
    ZoomOrigin origin = ZoomOrigin::manual;
    bool dynamicTilt = false;
    MotionPaceMode paceMode = MotionPaceMode::hold;
    ZoomClip automaticFocusProxyClip() const;
    static std::pair<double, double> dynamicTiltDelta(CompositionPoint focus);
    ScreenMotionState resolvedTarget(std::optional<CompositionPoint> automaticFocus) const;
    static ScreenMotionClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct CameraLayoutMode {
    bool operator==(const CameraLayoutMode &) const = default;
    bool fullscreen = false;
    CameraShape shape = CameraShape::square;
    static CameraLayoutMode decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct CameraMotionState {
    bool operator==(const CameraMotionState &) const = default;
    CameraLayoutMode layout;
    CompositionPoint position{.86, .82};
    double size = .35, roundness = .5, opacity = 1;
    static CameraMotionState decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct CameraMotionClip {
    bool operator==(const CameraMotionClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    TransitionTiming timing;
    CameraMotionState target;
    std::optional<QString> groupID;
    static CameraMotionClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct NormalizedOverlayRect {
    bool operator==(const NormalizedOverlayRect &) const = default;
    double x = .35, y = .39, width = .30, height = .22;
    NormalizedOverlayRect clamped() const;
    static NormalizedOverlayRect decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct OverlayTiming {
    bool operator==(const OverlayTiming &) const = default;
    double startTime = 0, duration = 3;
    double endTime() const {
        return startTime + duration;
    }
    bool contains(double time) const {
        return time >= startTime && time < endTime();
    }
    static OverlayTiming decode(const QJsonObject &);
    QJsonObject encode() const;
};
enum class MosaicEffectStyle { blur, spotlight };
enum class MosaicTransitionStyle { none, linear, smooth };
struct MosaicClip {
    bool operator==(const MosaicClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing;
    NormalizedOverlayRect sourceRect;
    double cornerRadius = .08;
    MosaicEffectStyle style = MosaicEffectStyle::blur;
    double intensity = .55, spotlightDimming = .22;
    MosaicTransitionStyle transitionStyle = MosaicTransitionStyle::none;
    double transitionInDuration = .3, transitionOutDuration = .3;
    static MosaicClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
enum class StickerAnimationPreset {
    none,
    fade,
    pop,
    slideLeft,
    slideRight,
    slideUp,
    slideDown,
    slideTopLeft,
    slideTopRight,
    slideBottomLeft,
    slideBottomRight
};
StickerAnimationPreset automaticStickerExit(StickerAnimationPreset);
struct EditableTitleSpec {
    bool operator==(const EditableTitleSpec &) const = default;
    QString text = QStringLiteral("标题文字");
    QString subtitle;
    QString preset = QStringLiteral("clean"); // clean | editorial | boldCard | kinetic | glassPill
    QString fontFamily;
    int fontWeight = 700; // 400..900
    HexColor textColor{HexColor::white};
    HexColor accentColor{0x3B82F6};
    HexColor backgroundColor{0x111827};
    double backgroundOpacity = 0.0;
    QString alignment = QStringLiteral("center"); // left | center | right
    bool glyphShadowEnabled = true;
    HexColor glyphShadowColor{HexColor::black};
    double glyphShadowRadius = 18.0;
    double glyphShadowOffsetX = 0.0;
    double glyphShadowOffsetY = 8.0;
    double glyphShadowOpacity = 0.55;
    static EditableTitleSpec decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct StickerClip {
    bool operator==(const StickerClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing;
    QString relativePath;
    CompositionPoint position{.5, .5};
    double width = .38, rotationDegrees = 0, opacity = 1, cornerRadius = 18, borderWidth = 0;
    HexColor borderColor{HexColor::white};
    double shadowOpacity = .28, shadowRadius = 24, shadowOffsetX = 0, shadowOffsetY = 10;
    StickerAnimationPreset animation = StickerAnimationPreset::pop;
    ElementMotionCurve animationCurve = ElementMotionCurve::swift;
    std::optional<StickerAnimationPreset> exitAnimation;
    double enterDuration = .7, exitDuration = .22, backdropBlur = 20;
    bool backdropBlurIncludesCamera = false, hidesScreen = false, hidesCamera = false;
    qint64 layerIndex = 0;
    bool aboveCamera = true;
    std::optional<EditableTitleSpec> titleSpec;
    bool isTitle() const { return titleSpec.has_value(); }
    static StickerClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct AudioClip {
    bool operator==(const AudioClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing;
    QString sourcePath;
    double sourceStart = 0;
    double playbackRate = 1;
    double volume = 1;
    bool isMuted = false;
    double fadeIn = 0;
    double fadeOut = 0;
    QString name;
    QString role;
    int lane = 0;
    bool ducksUnderSpeech = false;
    std::optional<VideoAudioOrigin> videoOrigin;
    bool isVoiceover() const { return role == QLatin1String("voiceover"); }
    static AudioClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct VideoClip {
    bool operator==(const VideoClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing;
    QString sourcePath;
    double sourceStart = 0;
    double playbackRate = 1;
    double volume = 1;
    bool isMuted = false;
    CompositionPoint position{.5, .5};
    double width = .42;
    double opacity = 1;
    double cornerRadius = 18;
    double rotationDegrees = 0;
    bool aboveCamera = true;
    qint64 layerIndex = 0;
    QString name;
    std::optional<VideoAudioAttachment> videoAudio;
    bool isFreezeFrame = false;
    std::optional<MediaRotation> mediaRotation;
    static VideoClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct MediaFolder {
    bool operator==(const MediaFolder &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString name;
    static MediaFolder decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ProjectMediaAsset {
    enum class Kind { video, audio, image };
    bool operator==(const ProjectMediaAsset &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    QString name;
    QString relativePath;
    Kind kind = Kind::video;
    double duration = 0;
    int width = 0;
    int height = 0;
    std::optional<QString> folderId;
    static ProjectMediaAsset decode(const QJsonObject &);
    QJsonObject encode() const;
};
enum class SubtitleFont { system, rounded, serif, mono };
enum class SubtitleEntrance { none, fade, rise, pop, typewriter };
enum class SubtitlePosition { bottom, center, top };
struct SubtitleStyle {
    bool operator==(const SubtitleStyle &) const = default;
    double fontScale = .038;
    double bottomMargin = .06;
    HexColor textColor{HexColor::white};
    HexColor backgroundColor{HexColor::black};
    double backgroundOpacity = .72;
    HexColor strokeColor{HexColor::black};
    double strokeWidth = 0;
    SubtitlePosition position = SubtitlePosition::bottom;
    SubtitleFont font = SubtitleFont::system;
    bool bold = true;
    bool showsSecondary = true;
    SubtitleEntrance entrance = SubtitleEntrance::fade;
    static SubtitleStyle decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct SubtitleCue {
    bool operator==(const SubtitleCue &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing{0, 2.5};
    QString text;
    std::optional<QString> secondaryText;
    bool manuallyEdited = false;
    static SubtitleCue decode(const QJsonObject &);
    QJsonObject encode() const;
};
enum class AnimationTemplate { lowerThird, headline, calloutBadge, stepCounter, quoteCard, customHtml };
struct AnimationClip {
    bool operator==(const AnimationClip &) const = default;
    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    OverlayTiming timing{0, 3.0};
    AnimationTemplate templateKind = AnimationTemplate::lowerThird;
    QString title = "重点标注";
    QString subtitle;
    QString badgeText = "01";
    QString htmlSource;
    CompositionPoint position{.5, .82};
    double width = .44;
    double opacity = 1.0;
    double rotationDegrees = 0.0;
    HexColor accentColor{0x38BDF8};
    HexColor backgroundColor{0x111827};
    HexColor textColor{HexColor::white};
    double backgroundOpacity = .88;
    double enterDuration = .45;
    double exitDuration = .30;
    bool aboveCamera = true;
    qint64 layerIndex = 0;
    double timeOffset = 0.0;
    double playbackRate = 1.0;
    QString sourcePath;
    static AnimationClip decode(const QJsonObject &);
    QJsonObject encode() const;
};
enum class SegmentTransitionKind { none, smoothSettle, dipToBlack };
struct SegmentTransition {
    bool operator==(const SegmentTransition &) const = default;
    SegmentTransitionKind kind = SegmentTransitionKind::smoothSettle;
    double duration = .24;
    static SegmentTransition decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct SegmentSceneStyle {
    bool operator==(const SegmentSceneStyle &) const = default;
    CanvasStyle canvas;
    CameraStyle camera;
    CursorStyle cursor;
    MotionStyle motion;
    std::optional<QString> presetName;
    static SegmentSceneStyle capture(const CanvasStyle &canvas, const CameraStyle &camera,
                                     const CursorStyle &cursor, const MotionStyle &motion,
                                     std::optional<QString> presetName = std::nullopt);
    void applyTo(CanvasStyle &outCanvas, CameraStyle &outCamera, CursorStyle &outCursor,
                 MotionStyle &outMotion) const;
    static SegmentSceneStyle decode(const QJsonObject &);
    QJsonObject encode() const;
};
HexColor mixHexColor(HexColor a, HexColor b, double t);
CanvasStyle blendCanvasStyle(const CanvasStyle &from, const CanvasStyle &to, double t);
CameraStyle blendCameraStyle(const CameraStyle &from, const CameraStyle &to, double t);
double smoothstepTransition(double elapsed, double duration);
struct TimelineTrackLocks {
    bool operator==(const TimelineTrackLocks &) const = default;
    bool primary = false;
    bool zoom = false;
    bool screenMotion = false;
    bool cameraMotion = false;
    bool overlays = false;
    bool audio = false;
    bool subtitles = false;
    bool isEmpty() const {
        return !primary && !zoom && !screenMotion && !cameraMotion && !overlays && !audio &&
               !subtitles;
    }
    bool isLocked(const QString &track) const;
    void setLocked(const QString &track, bool locked);
    static TimelineTrackLocks decode(const QJsonObject &);
    QJsonObject encode() const;
};
struct ProjectTimeline {
    bool operator==(const ProjectTimeline &) const = default;
    SourceSequence sourceSequence;
    QMap<QString, PrimarySegmentAudioOverrides> primarySegmentAudioOverrides;
    QVector<ZoomClip> zoomClips;
    QVector<ScreenMotionClip> screenMotionClips;
    QVector<CameraMotionClip> cameraMotionClips;
    QVector<MosaicClip> mosaicClips;
    QVector<StickerClip> stickerClips;
    QVector<AudioClip> audioClips;
    QVector<VideoClip> videoClips;
    QVector<MediaFolder> mediaFolders;
    QVector<ProjectMediaAsset> mediaAssets;
    QVector<SubtitleCue> subtitleCues;
    std::optional<SubtitleStyle> subtitleStyle;
    QVector<AnimationClip> animationClips;
    QVector<ScreenEffectClip> screenEffectClips;
    KeyboardHintEdits keyboardHintEdits;
    TimelineTrackLocks trackLocks;
    QMap<QString, SegmentSceneStyle> segmentSceneStyles;
    QMap<QString, SegmentTransition> segmentTransitions;
    bool isPrimarySegmentAudioDetached(const QString &segmentId) const;
    QString detachedGroupForPrimarySegment(const QString &segmentId) const;
    QString detachPrimarySegmentAudio(const QString &segmentId, const TimelineMap &map,
                                      QVector<AudioClip> clips);
    bool reattachVideoAudio(const QString &groupId);
    static ProjectTimeline decode(const QJsonObject &);
    QJsonObject encode() const;
};
} // namespace dogsc
