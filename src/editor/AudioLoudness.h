// Ports DogSCApp/AudioLoudnessAnalyzer.swift and AudioSourceProcessor.swift:
// ITU-R BS.1770-4 integrated loudness calibration (-16 LUFS target, lift-only up
// to +14 dB) and soft-knee peak limiting (-1.5 dBFS ceiling) shared by preview
// and export so vocal loudness matches between editor and exported files.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <QVector>
#include <optional>
#include <utility>
#include <vector>

namespace dogsc {

struct AudioLoudnessProfile {
    std::optional<double> integratedLUFS;
    float calibrationGain = 1.0f;
    bool hasAudibleProgramAudio = false;
    // Retain the original peak budget for the mix underneath narration.
    // Limiting an amplified effect must not turn up the entire programme.
    std::optional<float> originalPeak;

    static AudioLoudnessProfile unity() {
        return {std::nullopt, 1.0f, false, std::nullopt};
    }
    bool operator==(const AudioLoudnessProfile &) const = default;
};

class AudioLoudnessAnalyzer {
  public:
    static constexpr double targetLUFS = -16.0;
    static constexpr double maxBoostDB = 14.0;
    static constexpr double minimumLUFS = -42.0;
    static constexpr int analysisSampleRate = 48000;
    static constexpr int hopFrames = 4800; // 100 ms at 48 kHz (4 hops = 400 ms block)

    // Digital programme audio can be very quiet without the room noise
    // picked up by a microphone. Keep the same duration and transient gates.
    struct Calibration {
        double floorLUFS = minimumLUFS;
        double limitDB = maxBoostDB;
        static constexpr Calibration voice() {
            return {minimumLUFS, maxBoostDB};
        }
        static constexpr Calibration system() {
            return {-48.0, 24.0};
        }
        bool operator==(const Calibration &) const = default;
    };

    // Pure BS.1770-4 gating and calibration policy over 100 ms stereo hop
    // mean-square energies (after K-weighting).
    static AudioLoudnessProfile evaluate(const std::vector<double> &hopEnergies,
                                         Calibration calibration = Calibration::voice());

    // Streaming 48 kHz stereo K-weighted BS.1770-4 meter.
    class Meter {
      public:
        Meter();
        // Consumes interleaved stereo float32 frames at 48 kHz.
        void consumeInterleavedStereo(const float *samples, int frameCount);
        AudioLoudnessProfile profile(Calibration calibration = Calibration::voice()) const;
        const std::vector<double> &hopEnergies() const {
            return m_energies;
        }

      private:
        struct BiquadState {
            double z1 = 0.0;
            double z2 = 0.0;
        };
        // 2 stages (high-shelf, RLB high-pass) x 2 channels.
        BiquadState m_state[2][2]{};
        std::vector<double> m_energies;
        double m_accumulatedEnergy = 0.0;
        int m_accumulatedFrames = 0;
    };

    static AudioLoudnessProfile analyze48kStereoSamples(const std::vector<float> &left,
                                                        const std::vector<float> &right,
                                                        Calibration calibration = Calibration::voice());
};

// Voice-activity detector (VAD) over 100 ms K-weighted hop energies so audio
// speech ducking works directly from real microphone/vocal waveforms without
// requiring subtitles.
struct SpeechActivityDetector {
    static QVector<std::pair<double, double>>
    detectFromHopEnergies(const std::vector<double> &hopEnergies, double hopSeconds = 0.1,
                          double thresholdDB = -36.0, double padSeconds = 0.12,
                          double mergeGapSeconds = 0.35);
    static QVector<std::pair<double, double>>
    detectFromInterleaved(const float *samples, int frameCount, int channels, int sampleRate,
                          double startTime = 0.0, double thresholdDB = -36.0);
    static QVector<std::pair<double, double>>
    mergeRanges(QVector<std::pair<double, double>> ranges, double mergeGapSeconds = 0.10);
};

// Soft-knee peak limiter (-1.5 dBFS ceiling, AAC headroom) applied uniformly to
// calibrated vocal audio in both preview and export.
class AudioSourceProcessor {
  public:
    static constexpr float knee = 0.66834f;
    static constexpr float ceiling = 0.84140f; // -1.5 dBFS sample ceiling

    explicit AudioSourceProcessor(float gain = 1.0f, int sampleRate = 48000);
    void reset();
    void setGain(float gain);
    float gain() const {
        return m_gain;
    }
    void processInterleaved(float *samples, int frameCount, int channels);

  private:
    float m_gain = 1.0f;
    float m_envelope = 1.0f;
    float m_attack = 0.0f;
    float m_release = 0.0f;
};

} // namespace dogsc
