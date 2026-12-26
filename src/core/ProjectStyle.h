// RecorderCore/ProjectModel.swift, CanvasCustomAspectRatio.swift, ScreenFrameDefaults.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "InteractionSound.h"
#include "KeyboardHints.h"
#include "Primitives.h"
#include "ScreenOptics.h"
#include <QJsonObject>
#include <QSize>
namespace dogsc {
enum class CanvasAspectRatio {
    adaptive,
    landscape,
    standard,
    portrait,
    square,
    standardPortrait,
    cinema,
    cinemaPortrait,
    custom
};
enum class CanvasResolution { source, fullHD, quadHD, ultraHD };
enum class ScreenFrameStyle {
    none,
    windowLight,
    windowDark,
    browserLight,
    browserDark,
    devicePhone,
    deviceTablet,
    devicePhonePortrait,
    devicePhoneLandscape,
    deviceTabletPortrait,
    deviceTabletLandscape
};
enum class CameraShape { square, horizontal, vertical, original, circle };
enum class ScreenMotionStyle { focused, smooth };
enum class CursorMotionStyle { smooth, medium, rapid, none };
enum class CursorClickEffectStyle { none, ripple, glow, pulse, burst };
enum class OpeningSequencePreset { converge, sideSlide, light3D };
enum class OpeningSequenceElement { screen, camera, stickers };
enum class ZoomEasingPreset { linear, quadratic, cubic, quintic, spring, custom };
struct NormalizedCrop {
    bool operator==(const NormalizedCrop &) const = default;
    double x = 0, y = 0, width = 1, height = 1;
    NormalizedCrop clamped(double minimumSize = .02) const;
    static NormalizedCrop fromEdges(double left, double right, double top, double bottom,
                                    double minimumSize = .02);
};
struct BackgroundSource {
    bool operator==(const BackgroundSource &) const = default;
    enum class Kind { pattern, dynamicFlow, projectImage, systemImage, projectVideo, systemVideo };
    Kind kind = Kind::pattern;
    QString value = "黑曜石网格";
    bool isImage() const {
        return kind == Kind::projectImage || kind == Kind::systemImage;
    }
    bool isVideo() const {
        return kind == Kind::projectVideo || kind == Kind::systemVideo;
    }
};
struct ScreenFrameDefaults {
    double frameScale = 1, toolbarScale = 1, outerRadius = 24, contentRadius = 24,
           shadowStrength = .28, borderWidth = 0;
    HexColor borderColor{HexColor::white};
};
ScreenFrameDefaults screenFrameDefaults(ScreenFrameStyle style);
struct CanvasStyle {
    bool operator==(const CanvasStyle &) const = default;
    CanvasAspectRatio aspectRatio = CanvasAspectRatio::adaptive;
    double customWidth = 16, customHeight = 9;
    BackgroundSource backgroundSource;
    double padding = 100, contentScale = 1;
    CompositionPoint contentPosition{.5, .5};
    NormalizedCrop crop;
    double cornerRadius = 24, borderWidth = 0;
    HexColor borderColor{HexColor::white};
    double shadowStrength = .28, backgroundBlur = 0, insetOpacity = .125;
    ScreenFrameStyle screenFrame = ScreenFrameStyle::none;
    double screenFrameScale = 1, screenFrameToolbarScale = 1;
    std::optional<double> screenFrameOuterCornerRadius, screenFrameContentCornerRadius;
    QString screenFrameTitle, screenFrameBrowserAddress;
    double patternScale = 1, patternOpacity = 1;
    RecordingLens lens;
    PictureColor pictureColor;
    KeyboardHintStyle keyboardHints;
    std::optional<double> fixedAspectRatio() const;
    QSize pixelDimensions(CanvasResolution resolution,
                          std::optional<double> sourceAspectRatio = std::nullopt,
                          std::optional<QSize> sourcePixelSize = std::nullopt) const;
    void applyScreenFrameStyle(ScreenFrameStyle style);
    static CanvasStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct AudioStyle {
    bool operator==(const AudioStyle &) const = default;
    bool isSystemMuted = false, isMicrophoneMuted = false;
    double systemVolume = .82, microphoneVolume = .9;
    InteractionSoundMix interactionSound;
    static AudioStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct CameraBeautySettings {
    bool operator==(const CameraBeautySettings &) const = default;
    double smoothing = 0;
    double whitening = 0;
    bool isEnabled() const {
        return smoothing > 0 || whitening > 0;
    }
    CameraBeautySettings clamped() const {
        auto clamp01 = [](double v) { return std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 0.0; };
        return {clamp01(smoothing), clamp01(whitening)};
    }
    static CameraBeautySettings decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct CameraStyle {
    bool operator==(const CameraStyle &) const = default;
    CameraShape shape = CameraShape::square;
    CompositionPoint position{.96, .47};
    double size = .29, borderWidth = 3, shadowStrength = .25, roundness = .5;
    bool isMirrored = true, isHidden = false;
    double scaleDuringZoom = .7;
    CompositionPoint contentPosition{.5, .5};
    double contentScale = 1;
    CameraBeautySettings beauty;
    static CameraStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct OpeningSequence {
    bool operator==(const OpeningSequence &) const = default;
    bool isEnabled = false;
    OpeningSequencePreset preset = OpeningSequencePreset::light3D;
    ElementMotionCurve motionCurve = ElementMotionCurve::swift;
    double duration = 2.2, stagger = .16;
    QVector<OpeningSequenceElement> includedElements{OpeningSequenceElement::screen,
                                                     OpeningSequenceElement::camera,
                                                     OpeningSequenceElement::stickers};
    QVector<OpeningSequenceElement> elementOrder = includedElements;
    // Stable roster for the whole opening: only stickers present at the first
    // frame participate, even if others appear later.
    QVector<OpeningSequenceElement> availableElements(bool hasCamera, bool hasOpeningSticker) const;
    QVector<OpeningSequenceElement> participatingElements(bool hasCamera,
                                                          bool hasOpeningSticker) const;
    double maximumStagger(int elementCount) const;
    void normalizeTiming();
    static OpeningSequence decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct CursorStyle {
    bool operator==(const CursorStyle &) const = default;
    static constexpr double recordingDefaultSize = 1.3;
    static constexpr double legacyDefaultSize = 1.25;
    QString assetId = "system.automatic";
    double size = legacyDefaultSize;
    bool isVisible = true;
    bool pressesOnClick = true;
    double timeOffset = 0.0;
    bool hideWhenIdle = false;
    double idleDelay = 1.2;
    CursorClickEffectStyle clickEffectStyle = CursorClickEffectStyle::ripple;
    std::optional<HexColor> clickColor;
    double clickOpacity = .8, clickScale = 1, motionTiltStrength = 2;
    bool effectivelyVisible() const {
        return isVisible && assetId != QLatin1String("system.hidden");
    }
    void setVisible(bool visible) {
        isVisible = visible;
        if (visible && assetId == QLatin1String("system.hidden"))
            assetId = QStringLiteral("system.automatic");
    }
    double clickEffectDuration() const;
    bool showsClickEffect() const {
        return clickEffectStyle != CursorClickEffectStyle::none;
    }
    void setShowsClickEffect(bool enabled);
    static CursorStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};
struct MotionStyle {
    bool operator==(const MotionStyle &) const = default;
    ScreenMotionStyle screen = ScreenMotionStyle::focused;
    CursorMotionStyle cursor = CursorMotionStyle::smooth;
    double screenSpringMass = 2.4, screenSpringStiffness = 210, screenSpringDamping = 42;
    double cursorSpringMass = 2.8, cursorSpringStiffness = 450, cursorSpringDamping = 66;
    ZoomEasingPreset defaultZoomEasing = ZoomEasingPreset::spring;
    double defaultZoomTransitionDuration = .7;
    std::optional<double> defaultZoomScale;
    // Original authored ScreenMotionCreationStyle fields are retained intact.
    std::optional<QJsonObject> defaultScreenMotion;
    static MotionStyle decode(const QJsonObject &object);
    QJsonObject encode() const;
};
QString aspectRatioLabel(CanvasAspectRatio ratio);
QString resolutionLabel(CanvasResolution resolution);
} // namespace dogsc
