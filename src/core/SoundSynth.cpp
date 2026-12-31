#include "SoundSynth.h"
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace dogsc {
namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi_v<double>;

// Deterministic xorshift32 noise generator for reproducible SFX synthesis.
struct FastNoise {
    quint32 state = 0x5EED1234u;
    double nextSigned() {
        quint32 x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return (static_cast<double>(x) / 2147483648.0) - 1.0;
    }
};

double defaultDurationFor(const QString &preset) {
    if (preset == QLatin1String("whoosh")) return 0.45;
    if (preset == QLatin1String("pop")) return 0.14;
    if (preset == QLatin1String("chime")) return 0.65;
    if (preset == QLatin1String("click")) return 0.05;
    if (preset == QLatin1String("tick")) return 0.04;
    if (preset == QLatin1String("shutter")) return 0.18;
    if (preset == QLatin1String("riser")) return 0.85;
    if (preset == QLatin1String("success")) return 0.60;
    if (preset == QLatin1String("alert")) return 0.42;
    if (preset == QLatin1String("softThud")) return 0.24;
    return 0.35;
}

double defaultPitchFor(const QString &preset) {
    if (preset == QLatin1String("whoosh")) return 280.0;
    if (preset == QLatin1String("pop")) return 420.0;
    if (preset == QLatin1String("chime")) return 880.0;
    if (preset == QLatin1String("click")) return 1800.0;
    if (preset == QLatin1String("tick")) return 2400.0;
    if (preset == QLatin1String("shutter")) return 1400.0;
    if (preset == QLatin1String("riser")) return 220.0;
    if (preset == QLatin1String("success")) return 523.25; // C5
    if (preset == QLatin1String("alert")) return 660.0;
    if (preset == QLatin1String("softThud")) return 110.0;
    return 440.0;
}

} // namespace

QStringList SoundSynth::builtInPresets() {
    return {
        QStringLiteral("whoosh"),   QStringLiteral("pop"),    QStringLiteral("chime"),
        QStringLiteral("click"),    QStringLiteral("tick"),   QStringLiteral("shutter"),
        QStringLiteral("riser"),    QStringLiteral("success"), QStringLiteral("alert"),
        QStringLiteral("softThud"),
    };
}

bool SoundSynth::isSupportedPreset(const QString &preset) {
    return builtInPresets().contains(preset);
}

QVector<qint16> SoundSynth::synthesizeToPcm(const SoundSynthParams &params) {
    const QString preset =
        isSupportedPreset(params.preset) ? params.preset : QStringLiteral("whoosh");
    const int sr = std::clamp(params.sampleRate > 0 ? params.sampleRate : 48000, 8000, 96000);
    const double duration =
        std::clamp(params.duration > 0.0 ? params.duration : defaultDurationFor(preset), 0.03, 6.0);
    const double basePitch =
        std::clamp(params.pitchHz > 0.0 ? params.pitchHz : defaultPitchFor(preset), 40.0, 8000.0);
    const double gain = std::clamp(params.gain, 0.05, 1.0);

    const int totalSamples = std::max(1, static_cast<int>(std::round(duration * sr)));
    QVector<qint16> pcm(totalSamples, 0);

    FastNoise rng;
    double lpState = 0.0;
    double bpState = 0.0;
    double phase1 = 0.0;
    double phase2 = 0.0;

    for (int i = 0; i < totalSamples; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sr);
        const double u = static_cast<double>(i) / static_cast<double>(std::max(1, totalSamples - 1));
        double sample = 0.0;

        if (preset == QLatin1String("whoosh")) {
            const double env = std::sin(std::numbers::pi_v<double> * u);
            const double cutoff = std::clamp((basePitch + 1900.0 * env) / sr, 0.005, 0.45);
            const double n = rng.nextSigned();
            lpState += cutoff * (n - lpState);
            bpState += (cutoff * 0.4) * (lpState - bpState);
            sample = (lpState - bpState * 0.65) * env * 1.35;
        } else if (preset == QLatin1String("pop")) {
            const double env = std::exp(-t * 28.0) * std::min(1.0, t / 0.003);
            const double freq = basePitch * (1.0 + 1.4 * std::exp(-t * 45.0));
            phase1 += kTwoPi * freq / sr;
            sample = std::sin(phase1) * env;
        } else if (preset == QLatin1String("chime")) {
            const double env = std::exp(-t * 5.2) * std::min(1.0, t / 0.005);
            phase1 += kTwoPi * basePitch / sr;
            phase2 += kTwoPi * (basePitch * 1.4983) / sr; // musical fifth
            sample = (0.65 * std::sin(phase1) + 0.35 * std::sin(phase2) * std::exp(-t * 7.5)) * env;
        } else if (preset == QLatin1String("click")) {
            const double env = std::exp(-t * 140.0);
            phase1 += kTwoPi * basePitch / sr;
            sample = (0.7 * std::sin(phase1) + 0.3 * rng.nextSigned()) * env;
        } else if (preset == QLatin1String("tick")) {
            const double env = std::exp(-t * 180.0);
            phase1 += kTwoPi * basePitch / sr;
            sample = std::sin(phase1) * env;
        } else if (preset == QLatin1String("shutter")) {
            const double click1 = std::exp(-t * 110.0);
            const double t2 = std::max(0.0, t - duration * 0.42);
            const double click2 = (t >= duration * 0.42) ? std::exp(-t2 * 95.0) : 0.0;
            phase1 += kTwoPi * basePitch / sr;
            const double n = rng.nextSigned();
            lpState += 0.25 * (n - lpState);
            sample = (0.55 * lpState + 0.45 * std::sin(phase1)) * (click1 + 0.8 * click2);
        } else if (preset == QLatin1String("riser")) {
            const double env = std::pow(u, 1.6) * (u > 0.94 ? (1.0 - u) / 0.06 : 1.0);
            const double freq = basePitch * std::pow(4.0, u);
            phase1 += kTwoPi * freq / sr;
            const double n = rng.nextSigned();
            lpState += std::clamp(0.02 + 0.35 * u, 0.01, 0.45) * (n - lpState);
            sample = (0.62 * std::sin(phase1) + 0.38 * lpState) * env;
        } else if (preset == QLatin1String("success")) {
            // Two-note ascending major third -> fifth arpeggio
            const double noteFreq = (u < 0.38) ? basePitch : (basePitch * 1.4983);
            const double localT = (u < 0.38) ? t : (t - duration * 0.38);
            const double env = std::exp(-localT * 6.5) * std::min(1.0, localT / 0.004);
            phase1 += kTwoPi * noteFreq / sr;
            phase2 += kTwoPi * (noteFreq * 2.0) / sr;
            sample = (0.75 * std::sin(phase1) + 0.25 * std::sin(phase2)) * env;
        } else if (preset == QLatin1String("alert")) {
            const double pulse = (u < 0.45 || u > 0.55) ? 1.0 : 0.0;
            const double env = pulse * std::exp(-t * 4.5) * std::min(1.0, t / 0.004);
            phase1 += kTwoPi * basePitch / sr;
            phase2 += kTwoPi * (basePitch * 1.25) / sr;
            sample = (0.65 * std::sin(phase1) + 0.35 * std::sin(phase2)) * env;
        } else { // softThud
            const double env = std::exp(-t * 16.0) * std::min(1.0, t / 0.004);
            const double freq = basePitch * (0.55 + 0.95 * std::exp(-t * 22.0));
            phase1 += kTwoPi * freq / sr;
            sample = std::sin(phase1) * env;
        }

        // Gentle fade-out on the last 4 ms to eliminate DC clicks.
        const int fadeSamples = std::min(totalSamples / 4, static_cast<int>(sr * 0.004));
        if (fadeSamples > 0 && i >= totalSamples - fadeSamples) {
            sample *= static_cast<double>(totalSamples - 1 - i) / static_cast<double>(fadeSamples);
        }

        const double scaled = std::clamp(sample * gain, -1.0, 1.0);
        pcm[i] = static_cast<qint16>(std::lround(scaled * 32767.0));
    }
    return pcm;
}

bool SoundSynth::writeWavFile(const QString &outputPath, const SoundSynthParams &params,
                              QString *errorOut) {
    if (outputPath.trimmed().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("输出路径为空");
        return false;
    }
    const QVector<qint16> pcm = synthesizeToPcm(params);
    if (pcm.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("合成 PCM 数据为空");
        return false;
    }

    const QFileInfo fi(outputPath);
    if (!fi.dir().exists() && !QDir().mkpath(fi.dir().absolutePath())) {
        if (errorOut) *errorOut = QStringLiteral("无法创建输出目录");
        return false;
    }

    QSaveFile file(outputPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = file.errorString();
        return false;
    }

    const quint32 sampleRate =
        static_cast<quint32>(std::clamp(params.sampleRate > 0 ? params.sampleRate : 48000, 8000, 96000));
    const quint16 numChannels = 1;
    const quint16 bitsPerSample = 16;
    const quint32 byteRate = sampleRate * numChannels * (bitsPerSample / 8);
    const quint16 blockAlign = numChannels * (bitsPerSample / 8);
    const quint32 dataSize = static_cast<quint32>(pcm.size() * sizeof(qint16));
    const quint32 riffSize = 36 + dataSize;

    bool ok = true;
    auto writeRaw = [&](const char *data, qint64 len) {
        if (ok && file.write(data, len) != len)
            ok = false;
    };
    auto writeU32 = [&](quint32 v) {
        char buf[4];
        qToLittleEndian(v, buf);
        writeRaw(buf, 4);
    };
    auto writeU16 = [&](quint16 v) {
        char buf[2];
        qToLittleEndian(v, buf);
        writeRaw(buf, 2);
    };

    writeRaw("RIFF", 4);
    writeU32(riffSize);
    writeRaw("WAVE", 4);
    writeRaw("fmt ", 4);
    writeU32(16); // PCM chunk size
    writeU16(1);  // PCM format
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(bitsPerSample);
    writeRaw("data", 4);
    writeU32(dataSize);
    for (qint16 s : pcm) {
        if (!ok)
            break;
        char buf[2];
        qToLittleEndian(s, buf);
        writeRaw(buf, 2);
    }
    if (!ok || !file.commit()) {
        if (errorOut) *errorOut = file.errorString();
        file.cancelWriting();
        return false;
    }
    return true;
}

} // namespace dogsc
