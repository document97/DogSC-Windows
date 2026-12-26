#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <cstdint>

namespace dogsc {

struct SoundSynthParams {
    QString preset = QStringLiteral("whoosh");
    double duration = 0.0; // <= 0 uses preset default
    double pitchHz = 0.0;  // <= 0 uses preset default
    double gain = 0.82;    // 0.05 .. 1.0
    int sampleRate = 48000;
};

class SoundSynth {
  public:
    static QStringList builtInPresets();
    static bool isSupportedPreset(const QString &preset);

    // Synthesizes 48 kHz mono 16-bit signed PCM samples cleanly bounded to [-32767, 32767].
    static QVector<qint16> synthesizeToPcm(const SoundSynthParams &params);

    // Writes a standard RIFF/WAVE 16-bit PCM WAV file, creating parent directories if needed.
    static bool writeWavFile(const QString &outputPath, const SoundSynthParams &params,
                             QString *errorOut = nullptr);
};

} // namespace dogsc
