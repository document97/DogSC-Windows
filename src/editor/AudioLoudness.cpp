#include "AudioLoudness.h"
#include <algorithm>
#include <cmath>

namespace dogsc {
namespace {
// ITU-R BS.1770-4 Table 1 & Table 2 K-weighting biquad coefficients at 48 kHz:
// Stage 0 (spherical head high-shelf), Stage 1 (RLB high-pass).
struct BiquadCoeff {
    double b0, b1, b2, a1, a2;
};
constexpr BiquadCoeff kWeightingStages[2] = {
    {1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585},
    {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621},
};

inline double stepBiquad(double x, const BiquadCoeff &c, double &z1, double &z2) {
    const double y = c.b0 * x + z1;
    z1 = c.b1 * x - c.a1 * y + z2;
    z2 = c.b2 * x - c.a2 * y;
    return y;
}
} // namespace

AudioLoudnessProfile AudioLoudnessAnalyzer::evaluate(const std::vector<double> &hopEnergies,
                                                     Calibration calibration) {
    if (hopEnergies.size() < 4)
        return AudioLoudnessProfile::unity();
    std::vector<double> blockEnergies;
    blockEnergies.reserve(hopEnergies.size() - 3);
    for (size_t i = 0; i + 3 < hopEnergies.size(); ++i) {
        blockEnergies.push_back(
            0.25 * (hopEnergies[i] + hopEnergies[i + 1] + hopEnergies[i + 2] + hopEnergies[i + 3]));
    }

    constexpr int minimumAudibleBlocks = 8; // Ignore noise and isolated clicks.
    const double absoluteGateEnergy = std::pow(10.0, (-70.0 + 0.691) / 10.0);
    const double audibleFloorEnergy = std::pow(10.0, (calibration.floorLUFS + 0.691) / 10.0);

    std::vector<double> absolutePassed;
    absolutePassed.reserve(blockEnergies.size());
    int audibleBlockCount = 0;
    for (double e : blockEnergies) {
        if (e > absoluteGateEnergy)
            absolutePassed.push_back(e);
        if (e > audibleFloorEnergy)
            ++audibleBlockCount;
    }
    if (absolutePassed.empty() || audibleBlockCount < minimumAudibleBlocks)
        return AudioLoudnessProfile::unity();

    double absoluteSum = 0.0;
    for (double e : absolutePassed)
        absoluteSum += e;
    const double absoluteMean = absoluteSum / double(absolutePassed.size());
    const double absoluteLUFS = -0.691 + 10.0 * std::log10(absoluteMean);
    const double relativeGateEnergy = std::pow(10.0, (absoluteLUFS - 10.0 + 0.691) / 10.0);

    double gatedSum = 0.0;
    size_t gatedCount = 0;
    for (double e : absolutePassed) {
        if (e > relativeGateEnergy) {
            gatedSum += e;
            ++gatedCount;
        }
    }
    if (gatedCount == 0)
        return AudioLoudnessProfile::unity();

    const double gatedMean = gatedSum / double(gatedCount);
    const double integratedLUFS = -0.691 + 10.0 * std::log10(gatedMean);
    if (!std::isfinite(integratedLUFS) || integratedLUFS < calibration.floorLUFS)
        return AudioLoudnessProfile::unity();

    // Only lift quiet recordings; never attenuate a source already at/above target.
    const double boostDB = std::clamp(targetLUFS - integratedLUFS, 0.0, calibration.limitDB);
    const float gain = float(std::pow(10.0, boostDB / 20.0));
    return AudioLoudnessProfile{integratedLUFS, std::isfinite(gain) ? std::max(gain, 1.0f) : 1.0f,
                                true, std::nullopt};
}

AudioLoudnessAnalyzer::Meter::Meter() = default;

void AudioLoudnessAnalyzer::Meter::consumeInterleavedStereo(const float *samples, int frameCount) {
    if (!samples || frameCount <= 0)
        return;
    for (int f = 0; f < frameCount; ++f) {
        double l = std::isfinite(samples[f * 2]) ? double(samples[f * 2]) : 0.0;
        double r = std::isfinite(samples[f * 2 + 1]) ? double(samples[f * 2 + 1]) : 0.0;
        l = stepBiquad(l, kWeightingStages[0], m_state[0][0].z1, m_state[0][0].z2);
        l = stepBiquad(l, kWeightingStages[1], m_state[1][0].z1, m_state[1][0].z2);
        r = stepBiquad(r, kWeightingStages[0], m_state[0][1].z1, m_state[0][1].z2);
        r = stepBiquad(r, kWeightingStages[1], m_state[1][1].z1, m_state[1][1].z2);
        m_accumulatedEnergy += l * l + r * r;
        ++m_accumulatedFrames;
        if (m_accumulatedFrames == hopFrames) {
            m_energies.push_back(m_accumulatedEnergy / double(hopFrames));
            m_accumulatedFrames = 0;
            m_accumulatedEnergy = 0.0;
        }
    }
}

AudioLoudnessProfile AudioLoudnessAnalyzer::Meter::profile(Calibration calibration) const {
    return evaluate(m_energies, calibration);
}

AudioLoudnessProfile
AudioLoudnessAnalyzer::analyze48kStereoSamples(const std::vector<float> &left,
                                               const std::vector<float> &right,
                                               Calibration calibration) {
    const size_t count = std::min(left.size(), right.size());
    if (count == 0)
        return AudioLoudnessProfile::unity();
    std::vector<float> interleaved(count * 2);
    for (size_t i = 0; i < count; ++i) {
        interleaved[i * 2] = left[i];
        interleaved[i * 2 + 1] = right[i];
    }
    Meter meter;
    meter.consumeInterleavedStereo(interleaved.data(), int(count));
    return meter.profile(calibration);
}

QVector<std::pair<double, double>>
SpeechActivityDetector::detectFromHopEnergies(const std::vector<double> &hopEnergies,
                                              double hopSeconds, double thresholdDB,
                                              double padSeconds, double mergeGapSeconds) {
    QVector<std::pair<double, double>> raw;
    if (hopEnergies.empty() || hopSeconds <= 0.0)
        return raw;
    // Adaptive floor: require energy above absolute thresholdDB (LUFS-like scale)
    // AND at least 8 dB above the 15th-percentile noise floor when long enough.
    const double absFloor = std::pow(10.0, (thresholdDB + 0.691) / 10.0);
    double threshold = absFloor;
    if (hopEnergies.size() >= 10) {
        std::vector<double> sorted = hopEnergies;
        std::sort(sorted.begin(), sorted.end());
        const double noiseFloor = sorted[sorted.size() * 15 / 100];
        // Only raise threshold if noise floor itself is audible (steady fan/hum).
        if (noiseFloor > absFloor * 0.25)
            threshold = std::max(absFloor, noiseFloor * 6.3095734); // +8 dB above floor
    }
    const double totalDur = double(hopEnergies.size()) * hopSeconds;
    bool active = false;
    double segStart = 0.0;
    for (size_t i = 0; i < hopEnergies.size(); ++i) {
        const bool voiced = hopEnergies[i] > threshold;
        if (voiced && !active) {
            active = true;
            segStart = std::max(0.0, double(i) * hopSeconds - padSeconds);
        } else if (!voiced && active) {
            active = false;
            const double segEnd = std::min(totalDur, double(i) * hopSeconds + padSeconds);
            if (segEnd - segStart >= 0.08)
                raw.push_back({segStart, segEnd});
        }
    }
    if (active) {
        const double segEnd = totalDur;
        if (segEnd - segStart >= 0.08)
            raw.push_back({segStart, segEnd});
    }
    return mergeRanges(std::move(raw), mergeGapSeconds);
}

QVector<std::pair<double, double>>
SpeechActivityDetector::detectFromInterleaved(const float *samples, int frameCount, int channels,
                                              int sampleRate, double startTime,
                                              double thresholdDB) {
    if (!samples || frameCount <= 0 || channels <= 0 || sampleRate <= 0)
        return {};
    const int hop = std::max(sampleRate / 10, 1); // 100 ms
    std::vector<double> energies;
    energies.reserve(size_t(frameCount / hop) + 1);
    for (int f = 0; f < frameCount; f += hop) {
        const int n = std::min(hop, frameCount - f);
        double sumSq = 0.0;
        for (int i = 0; i < n; ++i) {
            double chSum = 0.0;
            for (int c = 0; c < channels; ++c) {
                const float v = samples[size_t(f + i) * size_t(channels) + size_t(c)];
                if (std::isfinite(v))
                    chSum += double(v) * double(v);
            }
            // Match stereo K-weighted scale (2 channels).
            sumSq += chSum * (2.0 / double(channels));
        }
        energies.push_back(sumSq / double(n));
    }
    auto ranges = detectFromHopEnergies(energies, double(hop) / double(sampleRate), thresholdDB);
    if (std::abs(startTime) > 1e-9) {
        for (auto &r : ranges) {
            r.first += startTime;
            r.second += startTime;
        }
    }
    return ranges;
}

QVector<std::pair<double, double>>
SpeechActivityDetector::mergeRanges(QVector<std::pair<double, double>> ranges,
                                    double mergeGapSeconds) {
    if (ranges.size() <= 1)
        return ranges;
    std::sort(ranges.begin(), ranges.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    QVector<std::pair<double, double>> merged;
    merged.reserve(ranges.size());
    for (const auto &r : ranges) {
        if (r.second <= r.first)
            continue;
        if (!merged.isEmpty() && r.first <= merged.last().second + mergeGapSeconds)
            merged.last().second = std::max(merged.last().second, r.second);
        else
            merged.push_back(r);
    }
    return merged;
}

AudioSourceProcessor::AudioSourceProcessor(float gain, int sampleRate) {
    const double sr = std::max(double(sampleRate), 1.0);
    m_attack = float(std::exp(-1.0 / (0.0008 * sr)));
    m_release = float(std::exp(-1.0 / (0.065 * sr)));
    setGain(gain);
}

void AudioSourceProcessor::reset() {
    m_envelope = 1.0f;
}

void AudioSourceProcessor::setGain(float gain) {
    m_gain = std::isfinite(gain) ? std::clamp(gain, 0.0f, 8.0f) : 1.0f;
}

void AudioSourceProcessor::processInterleaved(float *samples, int frameCount, int channels) {
    if (!samples || frameCount <= 0 || channels <= 0)
        return;
    const size_t count = size_t(frameCount) * size_t(channels);
    float maxPeak = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        const float a = std::abs(samples[i]);
        if (std::isfinite(a) && a > maxPeak)
            maxPeak = a;
    }
    if (m_envelope >= 0.9999f && maxPeak * m_gain <= knee) {
        if (m_gain != 1.0f) {
            for (size_t i = 0; i < count; ++i)
                samples[i] = std::isfinite(samples[i]) ? samples[i] * m_gain : 0.0f;
        }
        m_envelope = 1.0f;
        return;
    }
    constexpr float span = ceiling - knee;
    for (int f = 0; f < frameCount; ++f) {
        const size_t base = size_t(f) * size_t(channels);
        float peak = 0.0f;
        for (int ch = 0; ch < channels; ++ch) {
            const float scaled = samples[base + ch] * m_gain;
            samples[base + ch] = std::isfinite(scaled) ? scaled : 0.0f;
            peak = std::max(peak, std::abs(samples[base + ch]));
        }
        const float target = peak > knee ? std::min(1.0f, (knee + span * 0.5f) / peak) : 1.0f;
        const float coeff = target < m_envelope ? m_attack : m_release;
        m_envelope = coeff * m_envelope + (1.0f - coeff) * target;
        for (int ch = 0; ch < channels; ++ch) {
            const float v = samples[base + ch] * m_envelope;
            const float mag = std::abs(v);
            samples[base + ch] =
                mag > knee ? std::copysign(knee + span * std::tanh((mag - knee) / span), v) : v;
        }
    }
}

} // namespace dogsc
