// Screen optics, lens textures, 4-level effect scope, screen exposure,
// per-scene non-destructive picture color, and 6 built-in scene looks.
// Ports RecorderCore/RecordingLens.swift, ScreenEffects.swift, ShotOptics.swift,
// ScreenExposure.swift, PictureColor, and EditorSceneLook.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "Geometry.h"
#include <QJsonObject>
#include <QString>
#include <QUuid>
#include <QVector>
#include <cstdint>
#include <optional>

namespace dogsc {

struct RecorderProject;
struct OverlayTiming;

enum class LensTexture { crt, vhs, fisheye, film, macro, prism };

QString lensTextureId(LensTexture texture);
std::optional<LensTexture> parseLensTexture(const QString &id);

enum class ScreenEffectScope { whole, shotsOnly };

QString screenEffectScopeId(ScreenEffectScope scope);
std::optional<ScreenEffectScope> parseScreenEffectScope(const QString &id);

namespace LensComponents {
constexpr uint32_t none = 0;
constexpr uint32_t tracking = 1u << 0;
constexpr uint32_t motionBlur = 1u << 1;
constexpr uint32_t focus = 1u << 2;
constexpr uint32_t vignette = 1u << 3;
constexpr uint32_t texture = 1u << 4;
constexpr uint32_t appearance = focus | vignette | texture;
constexpr uint32_t all = tracking | motionBlur | appearance;
} // namespace LensComponents

struct RecordingLens {
    bool operator==(const RecordingLens &) const = default;

    bool tracksCursor = true;
    bool motionBlur = false;
    double motionBlurStrength = 0.6;
    bool usesDiagonalFocus = false;
    double depth = 0.0;
    double focusDirection = 0.0;
    double focusAngle = 0.0;
    double vignette = 0.0;
    std::optional<LensTexture> texture;
    double textureStrength = 0.55;
    double scanlineStrength = 0.45;
    std::optional<ScreenEffectScope> effectScope;

    bool hasScreenEffects() const;
    bool isDefault() const;
    ScreenEffectScope editingScope() const;
    bool isValid() const;
    RecordingLens clamped() const;

    static RecordingLens blend(const RecordingLens &from, const RecordingLens &to, double t);
    static RecordingLens decode(const QJsonObject &object);
    QJsonObject encode() const;
};

struct ScreenLook {
    bool operator==(const ScreenLook &) const = default;

    bool usesDiagonalFocus = false;
    double depth = 0.0;
    double focusDirection = 0.0;
    double focusAngle = 0.0;
    double vignette = 0.0;
    std::optional<LensTexture> texture;
    double textureStrength = 0.55;
    double scanlineStrength = 0.45;
    double effectWeight = 1.0;

    bool hasDepth() const { return depth > 1e-4; }
    bool hasVignette() const { return vignette > 1e-4; }
    bool hasTexture() const { return texture.has_value() && textureStrength > 1e-4; }
    bool isActive() const { return hasDepth() || hasVignette() || hasTexture(); }

    static ScreenLook fromLens(const RecordingLens &lens);
    static ScreenLook blend(const ScreenLook &from, const ScreenLook &to, double t,
                            uint32_t components = LensComponents::appearance);
};

struct ScreenExposure {
    bool operator==(const ScreenExposure &) const = default;

    // 2D quadratic flow field across the screen plane in pixel units:
    // flow(uv) = constant + uv.x * linearX + uv.y * linearY
    //          + uv.x^2 * quadXX + uv.y^2 * quadYY + uv.x*uv.y * quadXY
    CompositionPoint constant{};
    CompositionPoint linearX{};
    CompositionPoint linearY{};
    CompositionPoint quadXX{};
    CompositionPoint quadYY{};
    CompositionPoint quadXY{};
    double strength = 0.0;

    bool isActive() const;
};

struct ScreenEffectClip {
    bool operator==(const ScreenEffectClip &) const = default;

    QString id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
    double startTime = 0.0;
    double duration = 2.0;
    RecordingLens lens;
    uint32_t components = LensComponents::appearance;

    double endTime() const { return startTime + duration; }
    bool contains(double time) const { return time >= startTime && time < endTime(); }
    double edgeWeight(double time, double outputDuration) const;

    static ScreenEffectClip decode(const QJsonObject &object);
    QJsonObject encode() const;
};

// Evaluates the 4-level ScreenLook at `time`:
// 1. Project/segment base RecordingLens (scope: whole vs shotsOnly)
// 2. Active shot weight (zoom / screen motion framing progress)
// 3. Per-shot lens override on the active zoom or screen motion clip
// 4. Active ScreenEffectClip(s) with Hermite edge feathering
ScreenLook evaluateScreenLook(const RecordingLens &sceneLens, double shotWeight,
                              const std::optional<RecordingLens> &shotOverride,
                              uint32_t shotOverrideComponents,
                              const QVector<ScreenEffectClip> &effectClips, double time,
                              double outputDuration);

bool evaluateMotionBlurEnabled(const RecordingLens &sceneLens, double shotWeight,
                               const std::optional<RecordingLens> &shotOverride,
                               uint32_t shotOverrideComponents, double &outStrength);

// Non-destructive per-scene color grading (upstream e9f4645 PictureColor +
// optional fine-tuning parameters omitted from JSON when neutral).
struct PictureColor {
    bool operator==(const PictureColor &) const = default;

    enum class Look { natural, vivid, monochrome };

    Look look = Look::natural;
    double saturation = 1.0;
    double brightness = 0.0;
    double contrast = 1.0;
    double warmth = 0.0;

    bool isNeutral() const;
    bool isValid() const;
    PictureColor clamped() const;

    static QString lookId(Look look);
    static std::optional<Look> parseLook(const QString &id);
    static PictureColor blend(const PictureColor &from, const PictureColor &to, double t);
    static PictureColor decode(const QJsonObject &object);
    QJsonObject encode() const;
};

// Six built-in live scene looks (upstream c0cb025 EditorSceneLook.swift).
enum class SceneLookId { native, presentation, vertical, square, cinema, walkthrough };

struct SceneLookDescriptor {
    SceneLookId id = SceneLookId::native;
    QString key;
    QString title;
    QString presetUuid;
};

QVector<SceneLookDescriptor> builtInSceneLooks();
std::optional<SceneLookId> parseSceneLookId(const QString &keyOrUuid);
RecorderProject applySceneLook(const RecorderProject &baseline, SceneLookId look, bool cameraOnly);

} // namespace dogsc
