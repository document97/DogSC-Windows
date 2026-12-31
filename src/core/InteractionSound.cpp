// Interaction sound mix, 24 kHz PCM bank loader, waveform preview, and Mono catalog.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "InteractionSound.h"
#include "RecorderProject.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <memory>

namespace dogsc {
namespace {

double clamp01(double v, double fallback) {
    return std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : fallback;
}

QVector<InteractionSoundBank::Take> loadPcmBank(const QString &relativePath, int framesPerTake,
                                                int takeCount, bool mono,
                                                std::optional<int> fixedCentre = std::nullopt) {
    const QString root = InteractionSoundBank::soundtrackDirectory();
    if (root.isEmpty())
        return {};
    QFile file(QDir(root).filePath(relativePath));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray raw = file.readAll();
    const int samplesPerTake = framesPerTake * (mono ? 1 : 2);
    const qint64 expectedBytes = qint64(samplesPerTake) * takeCount * qint64(sizeof(int16_t));
    if (raw.size() != expectedBytes)
        return {};

    const auto *src = reinterpret_cast<const uchar *>(raw.constData());
    QVector<InteractionSoundBank::Take> result;
    result.reserve(takeCount);
    for (int t = 0; t < takeCount; ++t) {
        InteractionSoundBank::Take take;
        take.stereoPcm.reserve(size_t(framesPerTake) * 2);
        int peakFrame = 0;
        int peakAbs = -1;
        const int base = t * samplesPerTake;
        for (int i = 0; i < samplesPerTake; ++i) {
            const int16_t v = qFromLittleEndian<qint16>(src + (base + i) * 2);
            take.stereoPcm.push_back(v);
            if (mono)
                take.stereoPcm.push_back(v);
            const int mag = std::abs(int(v));
            const int frameIdx = mono ? i : (i / 2);
            if (mag > peakAbs) {
                peakAbs = mag;
                peakFrame = frameIdx;
            }
        }
        take.leadFrames = fixedCentre.value_or(peakFrame);
        result.push_back(std::move(take));
    }
    return result;
}

// Synthesizes smooth air-whoosh takes for Motion::original push & release
// (matching upstream MotionSoundPalette soft push/slide feel at 24 kHz stereo).
InteractionSoundBank::Take synthesizeOriginalMotionTake(bool push) {
    constexpr int rate = InteractionSoundBank::sampleRate;
    const double length = push ? 0.28 : 0.24;
    const int frames = int(std::round(length * rate));
    const double baseHz = push ? 235.0 : 195.0;
    const double glide = push ? 85.0 : -55.0;
    InteractionSoundBank::Take take;
    take.stereoPcm.resize(size_t(frames) * 2, 0);
    double phase = 0.0;
    double noise = 0.0;
    uint32_t seed = push ? 1977u : 2026u;
    double peak = 0.001;
    std::vector<double> mono(size_t(frames), 0.0);
    for (int i = 0; i < frames; ++i) {
        const double t = double(i) / double(rate);
        const double u = t / length;
        seed = seed * 1664525u + 1013904223u;
        const double white = (double(seed) / double(0xFFFFFFFFu)) * 2.0 - 1.0;
        noise += 0.12 * (white - noise);
        const double hz = std::max(60.0, baseHz + glide * std::exp(-t / 0.06));
        phase += 2.0 * 3.14159265358979323846 * hz / double(rate);
        const double attack = std::min(t / 0.055, 1.0);
        const double tail = std::min((length - t) / 0.03, 1.0);
        const double env = std::sin(attack * 1.5707963267948966) * tail * std::exp(-u * 2.6);
        const double sample = env * (0.20 * std::sin(phase) + 0.95 * noise);
        mono[size_t(i)] = sample;
        peak = std::max(peak, std::abs(sample));
    }
    const double scale = (0.36 * 32767.0) / peak;
    for (int i = 0; i < frames; ++i) {
        const int16_t s = static_cast<int16_t>(
            std::clamp(std::lround(mono[size_t(i)] * scale), -32768L, 32767L));
        take.stereoPcm[size_t(i) * 2] = s;
        take.stereoPcm[size_t(i) * 2 + 1] = s;
    }
    take.leadFrames = int(std::round((push ? 0.095 : 0.075) * rate));
    return take;
}

} // namespace

QString InteractionSoundMix::motionId(Motion v) {
    return v == Motion::original ? QStringLiteral("original") : QStringLiteral("bass");
}

std::optional<InteractionSoundMix::Motion> InteractionSoundMix::parseMotion(const QString &id) {
    if (id == QLatin1String("original"))
        return Motion::original;
    if (id == QLatin1String("bass"))
        return Motion::bass;
    return std::nullopt;
}

QString InteractionSoundMix::clickId(Click v) {
    switch (v) {
    case Click::quiet: return QStringLiteral("quiet");
    case Click::crisp: return QStringLiteral("crisp");
    case Click::trackpad: return QStringLiteral("trackpad");
    }
    return QStringLiteral("quiet");
}

std::optional<InteractionSoundMix::Click> InteractionSoundMix::parseClick(const QString &id) {
    if (id == QLatin1String("quiet"))
        return Click::quiet;
    if (id == QLatin1String("crisp"))
        return Click::crisp;
    if (id == QLatin1String("trackpad"))
        return Click::trackpad;
    return std::nullopt;
}

QString InteractionSoundMix::typingId(Typing v) {
    switch (v) {
    case Typing::felt: return QStringLiteral("felt");
    case Typing::walnut: return QStringLiteral("walnut");
    case Typing::laptop: return QStringLiteral("laptop");
    case Typing::typewriter: return QStringLiteral("typewriter");
    }
    return QStringLiteral("walnut");
}

std::optional<InteractionSoundMix::Typing> InteractionSoundMix::parseTyping(const QString &id) {
    if (id == QLatin1String("felt"))
        return Typing::felt;
    if (id == QLatin1String("walnut"))
        return Typing::walnut;
    if (id == QLatin1String("laptop"))
        return Typing::laptop;
    if (id == QLatin1String("typewriter"))
        return Typing::typewriter;
    return std::nullopt;
}

InteractionSoundMix InteractionSoundMix::clamped() const {
    InteractionSoundMix m = *this;
    m.motionVolume = clamp01(motionVolume, defaultMotionVolume);
    m.clickVolume = clamp01(clickVolume, defaultClickVolume);
    m.typingVolume = clamp01(typingVolume, defaultTypingVolume);
    return m;
}

InteractionSoundMix InteractionSoundMix::decode(const QJsonObject &object) {
    InteractionSoundMix m;
    if (object.isEmpty())
        return m;
    m.motionEnabled = object.value(QLatin1String("motionEnabled")).toBool(false);
    m.clickEnabled = object.value(QLatin1String("clickEnabled")).toBool(false);
    m.typingEnabled = object.value(QLatin1String("typingEnabled")).toBool(false);
    if (const auto v = parseMotion(object.value(QLatin1String("motion")).toString()))
        m.motion = *v;
    if (const auto v = parseClick(object.value(QLatin1String("click")).toString()))
        m.click = *v;
    if (const auto v = parseTyping(object.value(QLatin1String("typing")).toString()))
        m.typing = *v;
    if (object.contains(QLatin1String("motionVolume")))
        m.motionVolume = object.value(QLatin1String("motionVolume")).toDouble(defaultMotionVolume);
    if (object.contains(QLatin1String("clickVolume")))
        m.clickVolume = object.value(QLatin1String("clickVolume")).toDouble(defaultClickVolume);
    if (object.contains(QLatin1String("typingVolume")))
        m.typingVolume = object.value(QLatin1String("typingVolume")).toDouble(defaultTypingVolume);
    return m.clamped();
}

QJsonObject InteractionSoundMix::encode() const {
    const InteractionSoundMix c = clamped();
    if (c.isDefault())
        return {};
    return QJsonObject{
        {QStringLiteral("motionEnabled"), c.motionEnabled},
        {QStringLiteral("clickEnabled"), c.clickEnabled},
        {QStringLiteral("typingEnabled"), c.typingEnabled},
        {QStringLiteral("motion"), motionId(c.motion)},
        {QStringLiteral("click"), clickId(c.click)},
        {QStringLiteral("typing"), typingId(c.typing)},
        {QStringLiteral("motionVolume"), c.motionVolume},
        {QStringLiteral("clickVolume"), c.clickVolume},
        {QStringLiteral("typingVolume"), c.typingVolume},
    };
}

QString InteractionSoundBank::soundtrackDirectory() {
    QStringList candidates;
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty()) {
        candidates.push_back(QDir(appDir).filePath(QStringLiteral("resources/soundtrack")));
        candidates.push_back(QDir(appDir).filePath(QStringLiteral("../resources/soundtrack")));
        candidates.push_back(QDir(appDir).filePath(QStringLiteral("../../resources/soundtrack")));
    }
#ifdef DOGSC_SOURCE_DIR
    candidates.push_back(
        QDir(QString::fromUtf8(DOGSC_SOURCE_DIR)).filePath(QStringLiteral("resources/soundtrack")));
#endif
    candidates.push_back(QDir::current().filePath(QStringLiteral("resources/soundtrack")));
    for (const QString &dir : candidates) {
        if (QFileInfo::exists(QDir(dir).filePath(QStringLiteral("FeltKeys.pcm"))))
            return QDir(dir).absolutePath();
    }
    return {};
}

const QVector<InteractionSoundBank::Take> &
InteractionSoundBank::takesForKey(const QString &voiceKey) {
    static QMutex mutex;
    static QHash<QString, std::shared_ptr<QVector<Take>>> cache;
    static const QVector<Take> empty;

    QMutexLocker lock(&mutex);
    const auto it = cache.constFind(voiceKey);
    if (it != cache.constEnd() && it.value())
        return *it.value();

    QVector<Take> loaded;
    if (voiceKey == QLatin1String("typing.felt"))
        loaded = loadPcmBank(QStringLiteral("FeltKeys.pcm"), 4392, 8, true);
    else if (voiceKey == QLatin1String("typing.walnut"))
        loaded = loadPcmBank(QStringLiteral("Interaction/Walnut.pcm"), 4800, 4, false);
    else if (voiceKey == QLatin1String("typing.laptop"))
        loaded = loadPcmBank(QStringLiteral("Interaction/Laptop.pcm"), 3816, 3, false);
    else if (voiceKey == QLatin1String("typing.typewriter"))
        loaded = loadPcmBank(QStringLiteral("Interaction/Typewriter.pcm"), 4728, 3, false);
    else if (voiceKey == QLatin1String("click.quiet"))
        loaded = loadPcmBank(QStringLiteral("Interaction/QuietSwitch.pcm"), 3192, 2, false);
    else if (voiceKey == QLatin1String("click.crisp"))
        loaded = loadPcmBank(QStringLiteral("Interaction/CrispSwitch.pcm"), 2736, 2, false);
    else if (voiceKey == QLatin1String("click.trackpad"))
        loaded = loadPcmBank(QStringLiteral("Interaction/Trackpad.pcm"), 3600, 2, false);
    else if (voiceKey == QLatin1String("motion.bass.push"))
        loaded = loadPcmBank(QStringLiteral("Interaction/BassPush.pcm"), 21502, 1, false, 12363);
    else if (voiceKey == QLatin1String("motion.bass.release"))
        loaded = loadPcmBank(QStringLiteral("Interaction/BassReturn.pcm"), 15684, 1, false, 6688);
    else if (voiceKey == QLatin1String("motion.original.push"))
        loaded.push_back(synthesizeOriginalMotionTake(true));
    else if (voiceKey == QLatin1String("motion.original.release"))
        loaded.push_back(synthesizeOriginalMotionTake(false));
    else
        return empty;

    auto entry = std::make_shared<QVector<Take>>(std::move(loaded));
    const auto &ref = *entry;
    cache.insert(voiceKey, std::move(entry));
    return ref;
}

const InteractionSoundBank::Take *InteractionSoundBank::selectTake(const InteractionSoundMix &mix,
                                                                   InteractionSoundEventKind kind,
                                                                   double outputTime) {
    QString key;
    switch (kind) {
    case InteractionSoundEventKind::typing:
        if (!mix.typingEnabled)
            return nullptr;
        key = QStringLiteral("typing.") + InteractionSoundMix::typingId(mix.typing);
        break;
    case InteractionSoundEventKind::click:
        if (!mix.clickEnabled)
            return nullptr;
        key = QStringLiteral("click.") + InteractionSoundMix::clickId(mix.click);
        break;
    case InteractionSoundEventKind::motionPush:
        if (!mix.motionEnabled)
            return nullptr;
        key = QStringLiteral("motion.") + InteractionSoundMix::motionId(mix.motion) +
              QStringLiteral(".push");
        break;
    case InteractionSoundEventKind::motionRelease:
        if (!mix.motionEnabled)
            return nullptr;
        key = QStringLiteral("motion.") + InteractionSoundMix::motionId(mix.motion) +
              QStringLiteral(".release");
        break;
    }
    const auto &takes = takesForKey(key);
    if (takes.isEmpty() || !std::isfinite(outputTime) || outputTime < 0.0)
        return nullptr;
    if (takes.size() == 1)
        return &takes.first();
    const double phase = std::round(outputTime * 1000.0) * 0.61803398875;
    const double frac = phase - std::floor(phase);
    const int idx = std::clamp(int(frac * double(takes.size())), 0, int(takes.size()) - 1);
    return &takes[idx];
}

QByteArray InteractionSoundBank::wavBytesForVoice(const QString &voiceKey) {
    const QString lookup =
        voiceKey == QLatin1String("motion.bass")
            ? QStringLiteral("motion.bass.push")
            : (voiceKey == QLatin1String("motion.original") ? QStringLiteral("motion.original.push")
                                                            : voiceKey);
    const auto &takes = takesForKey(lookup);
    if (takes.isEmpty() || takes.first().stereoPcm.empty())
        return {};
    const auto &pcm = takes.first().stereoPcm;
    const uint32_t dataBytes = uint32_t(pcm.size() * sizeof(int16_t));
    QByteArray out;
    out.reserve(44 + int(dataBytes));
    auto writeU16 = [&](uint16_t v) {
        uchar b[2];
        qToLittleEndian(v, b);
        out.append(reinterpret_cast<const char *>(b), 2);
    };
    auto writeU32 = [&](uint32_t v) {
        uchar b[4];
        qToLittleEndian(v, b);
        out.append(reinterpret_cast<const char *>(b), 4);
    };
    out.append("RIFF", 4);
    writeU32(36u + dataBytes);
    out.append("WAVEfmt ", 8);
    writeU32(16u);
    writeU16(1u); // PCM
    writeU16(2u); // stereo
    writeU32(uint32_t(sampleRate));
    writeU32(uint32_t(sampleRate * 2 * 2));
    writeU16(4u);  // block align
    writeU16(16u); // bits per sample
    out.append("data", 4);
    writeU32(dataBytes);
    for (int16_t s : pcm)
        writeU16(static_cast<uint16_t>(s));
    return out;
}

QVector<double> InteractionSoundBank::waveformPreviewBars(const QString &voiceKey, int barCount) {
    const int n = std::clamp(barCount, 4, 64);
    QVector<double> bars(n, 0.12);
    const QString lookup =
        voiceKey == QLatin1String("motion.bass")
            ? QStringLiteral("motion.bass.push")
            : (voiceKey == QLatin1String("motion.original") ? QStringLiteral("motion.original.push")
                                                            : voiceKey);
    const auto &takes = takesForKey(lookup);
    if (takes.isEmpty() || takes.first().stereoPcm.empty())
        return bars;
    const auto &pcm = takes.first().stereoPcm;
    const size_t totalFrames = pcm.size() / 2;
    if (totalFrames == 0)
        return bars;
    double maxPeak = 1e-4;
    for (int b = 0; b < n; ++b) {
        const size_t f0 = (size_t(b) * totalFrames) / size_t(n);
        const size_t f1 = std::max(f0 + 1, (size_t(b + 1) * totalFrames) / size_t(n));
        double peak = 0.0;
        for (size_t f = f0; f < std::min(f1, totalFrames); ++f) {
            const double l = std::abs(double(pcm[f * 2])) / 32768.0;
            const double r = std::abs(double(pcm[f * 2 + 1])) / 32768.0;
            peak = std::max(peak, std::max(l, r));
        }
        bars[b] = peak;
        maxPeak = std::max(maxPeak, peak);
    }
    for (double &v : bars)
        v = std::clamp(0.14 + 0.86 * (v / maxPeak), 0.14, 1.0);
    return bars;
}

void InteractionSoundBank::mixIntoBuffer(float *interleaved, int frames, int outputSampleRate,
                                         int channels, double startOutputTime,
                                         const InteractionSoundMix &mix,
                                         const QVector<InteractionSoundEvent> &events) {
    if (!interleaved || frames <= 0 || outputSampleRate <= 0 || channels <= 0 || !mix.isActive() ||
        events.isEmpty())
        return;

    const double blockDuration = double(frames) / double(outputSampleRate);
    const double blockEnd = startOutputTime + blockDuration;
    const double rateRatio = double(sampleRate) / double(outputSampleRate);

    for (const auto &ev : events) {
        const Take *take = selectTake(mix, ev.kind, ev.outputTime);
        if (!take || take->stereoPcm.empty())
            continue;
        const int takeFrames = int(take->stereoPcm.size() / 2);
        const double leadSec = double(take->leadFrames) / double(sampleRate);
        const double takeStart = ev.outputTime - leadSec;
        const double takeEnd = takeStart + double(takeFrames) / double(sampleRate);
        if (takeEnd <= startOutputTime || takeStart >= blockEnd)
            continue;

        double channelVol = 0.0;
        switch (ev.kind) {
        case InteractionSoundEventKind::typing:
            channelVol = mix.typingVolume *
                         (mix.typing == InteractionSoundMix::Typing::felt
                              ? InteractionSoundMix::feltStrokeGain
                              : 1.0);
            break;
        case InteractionSoundEventKind::click: channelVol = mix.clickVolume; break;
        case InteractionSoundEventKind::motionPush:
        case InteractionSoundEventKind::motionRelease: channelVol = mix.motionVolume; break;
        }
        const float gain = float(channelVol * ev.gain) / 32768.0f;
        if (gain <= 1e-7f)
            continue;

        const int iStart =
            std::max(0, int(std::floor((takeStart - startOutputTime) * double(outputSampleRate))));
        const int iEnd =
            std::min(frames, int(std::ceil((takeEnd - startOutputTime) * double(outputSampleRate))));
        for (int i = iStart; i < iEnd; ++i) {
            const double outT = startOutputTime + double(i) / double(outputSampleRate);
            const double srcPos = (outT - takeStart) * double(sampleRate);
            if (srcPos < 0.0 || srcPos >= double(takeFrames - 1))
                continue;
            const int idx0 = int(srcPos);
            const int idx1 = std::min(idx0 + 1, takeFrames - 1);
            const float frac = float(srcPos - double(idx0));
            const float l = (float(take->stereoPcm[size_t(idx0) * 2]) * (1.0f - frac) +
                             float(take->stereoPcm[size_t(idx1) * 2]) * frac) *
                            gain;
            const float r = (float(take->stereoPcm[size_t(idx0) * 2 + 1]) * (1.0f - frac) +
                             float(take->stereoPcm[size_t(idx1) * 2 + 1]) * frac) *
                            gain;
            if (channels == 1) {
                interleaved[i] = std::clamp(interleaved[i] + 0.5f * (l + r), -1.0f, 1.0f);
            } else {
                interleaved[i * channels] =
                    std::clamp(interleaved[i * channels] + l, -1.0f, 1.0f);
                interleaved[i * channels + 1] =
                    std::clamp(interleaved[i * channels + 1] + r, -1.0f, 1.0f);
            }
        }
        (void)rateRatio;
    }
}

QVector<BuiltInSoundtrackCue> InteractionSoundBank::builtInSoundtrackCues() {
    const QString root = soundtrackDirectory();
    auto makeCue = [&](const QString &id, const QString &title, const QString &fileName,
                       bool isMusic) {
        BuiltInSoundtrackCue c;
        c.id = id;
        c.title = title;
        c.fileName = fileName;
        c.isMusic = isMusic;
        if (!root.isEmpty()) {
            const QString candidate = QDir(root).filePath(fileName);
            if (QFileInfo::exists(candidate))
                c.resolvedPath = candidate;
        }
        return c;
    };
    return {
        makeCue(QStringLiteral("Drift"), QStringLiteral("低空飞行"), QStringLiteral("Drift.m4a"),
                true),
        makeCue(QStringLiteral("NightRadio"), QStringLiteral("夜间电台"),
                QStringLiteral("NightRadio.m4a"), true),
        makeCue(QStringLiteral("Glass"), QStringLiteral("玻璃和弦"), QStringLiteral("Glass.m4a"),
                false),
        makeCue(QStringLiteral("Sweep"), QStringLiteral("轻扫"), QStringLiteral("Sweep.m4a"),
                false),
    };
}

QVector<InteractionSoundEvent>
collectInteractionSoundEvents(const RecorderProject &project,
                              const QVector<PointerGroup> &pointerGroups, double outputDuration) {
    QVector<InteractionSoundEvent> events;
    const auto silentKeys = project.timeline.keyboardHintEdits.silentMarkerKeys();

    for (const auto &group : pointerGroups) {
        for (const auto &ev : group.events) {
            if (ev.time < 0.0 || (outputDuration > 0.0 && ev.time > outputDuration))
                continue;
            if (ev.kind == QLatin1String("key_typing") ||
                ev.kind == QLatin1String("key_shortcut")) {
                const QString key =
                    KeyboardMarker::makeKey(group.segmentId, KeyboardMarker::makeTick(ev.time));
                if (!silentKeys.contains(key))
                    events.push_back({ev.time, InteractionSoundEventKind::typing, 1.0});
            } else if (ev.kind == QLatin1String("leftClick") ||
                       ev.kind == QLatin1String("rightClick") || ev.kind == QLatin1String("down") ||
                       ev.kind == QLatin1String("leftDown") ||
                       ev.kind == QLatin1String("rightDown")) {
                events.push_back({ev.time, InteractionSoundEventKind::click, 1.0});
            }
        }
    }

    for (const auto &z : project.timeline.zoomClips) {
        if (z.scale > 1.02) {
            events.push_back({z.startTime, InteractionSoundEventKind::motionPush, 1.0});
            events.push_back({z.endTime, InteractionSoundEventKind::motionRelease, 0.9});
        }
    }
    for (const auto &m : project.timeline.screenMotionClips) {
        events.push_back({m.timing.startTime, InteractionSoundEventKind::motionPush, 1.0});
        events.push_back({m.timing.endTime(), InteractionSoundEventKind::motionRelease, 0.9});
    }

    std::sort(events.begin(), events.end(),
              [](const InteractionSoundEvent &a, const InteractionSoundEvent &b) {
                  return a.outputTime < b.outputTime;
              });
    return events;
}

} // namespace dogsc
