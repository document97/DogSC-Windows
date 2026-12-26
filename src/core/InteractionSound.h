// Interaction sound mix (4 typing + 3 click + 2 motion voices),
// 24 kHz PCM bank loader, waveform preview bars, and Mono built-in soundtrack catalog.
// Ports RecorderCore/InteractionSoundMix.swift, InteractionSoundSamples.swift,
// and EditorSoundShelf.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "KeyboardHints.h"
#include "Timeline.h"
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <cstdint>
#include <optional>
#include <vector>

namespace dogsc {

struct RecorderProject;

struct InteractionSoundMix {
    bool operator==(const InteractionSoundMix &) const = default;

    enum class Motion { original, bass };
    enum class Click { quiet, crisp, trackpad };
    enum class Typing { felt, walnut, laptop, typewriter };

    static constexpr double defaultMotionVolume = 0.55;
    static constexpr double defaultClickVolume = 0.40;
    static constexpr double defaultTypingVolume = 0.45;
    static constexpr double feltStrokeGain = 0.69;

    bool motionEnabled = false;
    bool clickEnabled = false;
    bool typingEnabled = false;

    Motion motion = Motion::bass;
    Click click = Click::quiet;
    Typing typing = Typing::walnut;

    double motionVolume = defaultMotionVolume;
    double clickVolume = defaultClickVolume;
    double typingVolume = defaultTypingVolume;

    bool isActive() const {
        return (motionEnabled && motionVolume > 1e-4) || (clickEnabled && clickVolume > 1e-4) ||
               (typingEnabled && typingVolume > 1e-4);
    }
    bool isDefault() const { return !motionEnabled && !clickEnabled && !typingEnabled; }

    static QString motionId(Motion v);
    static std::optional<Motion> parseMotion(const QString &id);
    static QString clickId(Click v);
    static std::optional<Click> parseClick(const QString &id);
    static QString typingId(Typing v);
    static std::optional<Typing> parseTyping(const QString &id);

    InteractionSoundMix clamped() const;
    static InteractionSoundMix decode(const QJsonObject &object);
    QJsonObject encode() const;
};

enum class InteractionSoundEventKind { typing, click, motionPush, motionRelease };

struct InteractionSoundEvent {
    bool operator==(const InteractionSoundEvent &) const = default;

    double outputTime = 0.0;
    InteractionSoundEventKind kind = InteractionSoundEventKind::click;
    double gain = 1.0;
};

struct BuiltInSoundtrackCue {
    QString id;        // "Drift", "NightRadio", "Glass", "Sweep"
    QString title;     // "低空飞行", "夜间电台", "玻璃和弦", "轻扫"
    QString fileName;  // "Drift.m4a", ...
    bool isMusic = true;
    QString resolvedPath;
};

class InteractionSoundBank {
  public:
    static constexpr int sampleRate = 24000;

    struct Take {
        std::vector<int16_t> stereoPcm; // interleaved L/R at 24 kHz
        int leadFrames = 0;
    };

    // Locates the soundtrack resource root directory (bundled app dir or repo source dir).
    static QString soundtrackDirectory();

    // Returns the loaded 24 kHz stereo Int16LE takes for a voice key:
    // "typing.felt", "typing.walnut", "typing.laptop", "typing.typewriter",
    // "click.quiet", "click.crisp", "click.trackpad",
    // "motion.original.push", "motion.original.release",
    // "motion.bass.push", "motion.bass.release".
    static const QVector<Take> &takesForKey(const QString &voiceKey);

    // Deterministic take selection matching upstream golden-ratio phase hash.
    static const Take *selectTake(const InteractionSoundMix &mix, InteractionSoundEventKind kind,
                                  double outputTime);

    // Builds an in-memory 24 kHz 16-bit stereo WAV buffer for lightweight audition playback.
    static QByteArray wavBytesForVoice(const QString &voiceKey);

    // Computes normalized peak envelope bars (0..1) from the actual PCM waveform for UI display.
    static QVector<double> waveformPreviewBars(const QString &voiceKey, int barCount = 16);

    // Mixes all active interaction sound events into an interleaved float buffer.
    // Zero-cost early return when !mix.isActive() or events is empty.
    static void mixIntoBuffer(float *interleaved, int frames, int outputSampleRate, int channels,
                              double startOutputTime, const InteractionSoundMix &mix,
                              const QVector<InteractionSoundEvent> &events);

    // Returns the 4 Mono built-in soundtrack cues with resolved local file paths.
    static QVector<BuiltInSoundtrackCue> builtInSoundtrackCues();
};

// Collects all interaction sound trigger events (typing, clicks, zoom/3D motion push & release)
// on the output timeline clock, respecting muted/removed keyboard hints.
QVector<InteractionSoundEvent>
collectInteractionSoundEvents(const RecorderProject &project,
                              const QVector<PointerGroup> &pointerGroups, double outputDuration);

} // namespace dogsc
