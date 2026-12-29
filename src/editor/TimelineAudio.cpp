#include "TimelineAudio.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
namespace dogsc {
namespace {
constexpr double unitScaleEpsilon = 0.000001;
bool isUnitScale(double scale) {
    return std::abs(scale - 1) <= unitScaleEpsilon;
}
qint64 frameAt(double seconds, int rate) {
    return std::llround(seconds * rate);
}
} // namespace

AudioTimeStretcher::AudioTimeStretcher(int channels, int windowFrames, int toleranceFrames)
    : m_channels(std::max(channels, 1)), m_window(std::max(windowFrames / 2 * 2, 64)),
      m_hop(m_window / 2), m_tolerance(std::max(toleranceFrames, 0)) {
    // A periodic Hann window sums to exactly one at 50% overlap.
    m_hann.resize(size_t(m_window));
    for (int i = 0; i < m_window; ++i)
        m_hann[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / m_window));
    reset();
}

void AudioTimeStretcher::reset() {
    m_input.clear();
    m_inputBase = 0;
    m_inputEnded = false;
    m_analysis = 0;
    m_previous = 0;
    m_started = false;
    m_overlap.assign(size_t(m_hop) * m_channels, 0.f);
    m_ready.clear();
    m_readyOffset = 0;
}

float AudioTimeStretcher::sample(qint64 frame, int channel) const {
    const qint64 index = frame - m_inputBase;
    if (index < 0 || index >= qint64(m_input.size() / m_channels))
        return 0;
    return m_input[size_t(index) * m_channels + channel];
}

bool AudioTimeStretcher::ensureInput(qint64 endFrame,
                                     const std::function<int(float *, int)> &pull) {
    std::vector<float> chunk;
    while (!m_inputEnded) {
        const qint64 available = m_inputBase + qint64(m_input.size() / m_channels);
        if (available >= endFrame)
            break;
        const int wanted = int(std::max<qint64>(endFrame - available, 1024));
        chunk.resize(size_t(wanted) * m_channels);
        const int produced = std::clamp(pull(chunk.data(), wanted), 0, wanted);
        m_input.insert(m_input.end(), chunk.begin(), chunk.begin() + qint64(produced) * m_channels);
        if (produced < wanted)
            m_inputEnded = true;
    }
    return true;
}

void AudioTimeStretcher::synthesize(double scale, const std::function<int(float *, int)> &pull) {
    const qint64 nominal = std::llround(m_analysis);
    qint64 chosen = nominal;
    if (m_started) {
        // Pick the analysis window that best continues the previous one.
        const qint64 natural = m_previous + m_hop;
        ensureInput(std::max(nominal + m_tolerance, natural) + m_window, pull);
        double best = -std::numeric_limits<double>::infinity();
        for (qint64 delta = -m_tolerance; delta <= m_tolerance; ++delta) {
            const qint64 candidate = nominal + delta;
            if (candidate < m_inputBase)
                continue;
            double correlation = 0, energy = 1e-9;
            for (int i = 0; i < m_hop; i += 2) {
                float c = 0, n = 0;
                for (int channel = 0; channel < m_channels; ++channel) {
                    c += sample(candidate + i, channel);
                    n += sample(natural + i, channel);
                }
                correlation += double(c) * n;
                energy += double(c) * c;
            }
            const double score = correlation / std::sqrt(energy);
            if (score > best) {
                best = score;
                chosen = candidate;
            }
        }
    }
    m_started = true;
    ensureInput(chosen + m_window, pull);
    const size_t base = m_ready.size();
    m_ready.resize(base + size_t(m_hop) * m_channels);
    for (int i = 0; i < m_hop; ++i)
        for (int channel = 0; channel < m_channels; ++channel) {
            const size_t at = size_t(i) * m_channels + channel;
            m_ready[base + at] = m_overlap[at] + sample(chosen + i, channel) * m_hann[size_t(i)];
            m_overlap[at] = sample(chosen + m_hop + i, channel) * m_hann[size_t(m_hop + i)];
        }
    m_previous = chosen;
    m_analysis += m_hop * scale;
    // Keep only what the next search can reach.
    const qint64 keepFrom = std::min(std::llround(m_analysis) - m_tolerance, chosen + m_hop);
    const qint64 drop = std::clamp<qint64>(keepFrom - m_inputBase, 0, qint64(m_input.size() / m_channels));
    if (drop > 0) {
        m_input.erase(m_input.begin(), m_input.begin() + drop * m_channels);
        m_inputBase += drop;
    }
}

void AudioTimeStretcher::process(float *out, int frames, double scale,
                                 const std::function<int(float *, int)> &pull) {
    const double safeScale = std::isfinite(scale) && scale > 0 ? scale : 1;
    int written = 0;
    while (written < frames) {
        const size_t available = (m_ready.size() - m_readyOffset) / m_channels;
        if (available == 0) {
            m_ready.clear();
            m_readyOffset = 0;
            synthesize(safeScale, pull);
            continue;
        }
        const int n = int(std::min<size_t>(available, size_t(frames - written)));
        std::copy_n(m_ready.begin() + qint64(m_readyOffset), size_t(n) * m_channels,
                    out + size_t(written) * m_channels);
        m_readyOffset += size_t(n) * m_channels;
        written += n;
    }
}

TimelineAudioTrackRenderer::TimelineAudioTrackRenderer(TimelineCompositionTrack track,
                                                       std::unique_ptr<AudioSampleSource> source,
                                                       int sampleRate, int channels,
                                                       SourceFactory overrideFactory)
    : m_track(std::move(track)), m_source(std::move(source)),
      m_overrideFactory(std::move(overrideFactory)), m_activeSource(m_source.get()),
      m_rate(std::max(sampleRate, 1)), m_channels(std::max(channels, 1)),
      m_stretcher(m_channels) {}

AudioSampleSource *
TimelineAudioTrackRenderer::sourceFor(const TimelineCompositionSegment &segment) {
    if (segment.sourcePathOverride.isEmpty())
        return m_source.get();
    if (const auto it = m_overrideSources.constFind(segment.sourcePathOverride);
        it != m_overrideSources.cend())
        return it.value().get();
    if (!m_overrideFactory)
        return nullptr;
    try {
        auto opened = m_overrideFactory(segment.sourcePathOverride);
        std::shared_ptr<AudioSampleSource> shared(std::move(opened));
        m_overrideSources.insert(segment.sourcePathOverride, shared);
        return shared.get();
    } catch (...) {
        m_overrideSources.insert(segment.sourcePathOverride, nullptr);
        return nullptr;
    }
}

void TimelineAudioTrackRenderer::seek(double outputTime) {
    m_cursor = frameAt(std::isfinite(outputTime) ? std::max(outputTime, 0.0) : 0, m_rate);
    m_segment = -1;
    m_stretcher.reset();
}

double TimelineAudioTrackRenderer::position() const {
    return double(m_cursor) / m_rate;
}

void TimelineAudioTrackRenderer::enter(const TimelineCompositionSegment &segment, qint64 frame) {
    const double offsetInSegment = std::max(0.0, double(frame) / m_rate - segment.outputStart);
    const double target =
        std::max(0.0, segment.sourceStart + offsetInSegment * segment.sourceTimeScale);
    const int index = int(&segment - m_track.segments().constData());
    AudioSampleSource *nextSource = sourceFor(segment);
    // A cut that continues exactly where the previous 1x insert ended keeps
    // reading: re-seeking a compressed stream could click at the join.
    // Whenever the previous segment was retimed (sourceTimeScale != 1.0), WSOLA
    // lookahead advanced the underlying decoder ahead of m_sourcePosition, so we
    // must re-seek cleanly and flush the stretcher before entering 1.0x playback.
    const bool sameSource = nextSource && nextSource == m_activeSource;
    const bool continuous = sameSource && m_segment >= 0 && index == m_segment + 1 &&
                            isUnitScale(m_track.segments()[m_segment].sourceTimeScale) &&
                            isUnitScale(segment.sourceTimeScale) &&
                            std::abs(target - m_sourcePosition) < 1.5 / m_rate;
    m_activeSource = nextSource;
    m_stretcher.reset();
    if (!continuous && m_activeSource) {
        m_activeSource->seek(target);
        m_sourcePosition = target;
    }
    m_segment = index;
}

void TimelineAudioTrackRenderer::render(float *out, int frames) {
    const auto &segments = m_track.segments();
    int done = 0;
    while (done < frames) {
        float *target = out + size_t(done) * m_channels;
        // Last segment starting at or before the cursor frame.
        const auto after = std::upper_bound(segments.cbegin(), segments.cend(), m_cursor,
                                            [this](qint64 frame, const auto &segment) {
                                                return frame < frameAt(segment.outputStart, m_rate);
                                            });
        const int index = int(after - segments.cbegin()) - 1;
        const bool inside =
            index >= 0 && m_cursor < frameAt(segments[index].outputStart +
                                                 segments[index].outputDuration,
                                             m_rate);
        if (!inside) {
            // A gap is silence up to the next inserted range; reset segment & stretcher
            // so re-entering any subsequent segment always seeks cleanly.
            if (m_segment >= 0) {
                m_segment = -1;
                m_stretcher.reset();
            }
            const qint64 next = after == segments.cend() ? std::numeric_limits<qint64>::max()
                                                         : frameAt(after->outputStart, m_rate);
            const int n = int(std::clamp<qint64>(next - m_cursor, 1, frames - done));
            std::fill_n(target, size_t(n) * m_channels, 0.f);
            m_cursor += n;
            done += n;
            continue;
        }
        const auto &segment = segments[index];
        const qint64 end = frameAt(segment.outputStart + segment.outputDuration, m_rate);
        const int n = int(std::min<qint64>(end - m_cursor, frames - done));
        if (m_segment != index)
            enter(segment, m_cursor);
        if (!m_activeSource) {
            std::fill_n(target, size_t(n) * m_channels, 0.f);
        } else if (isUnitScale(segment.sourceTimeScale)) {
            const int produced = std::clamp(m_activeSource->read(target, n), 0, n);
            std::fill(target + size_t(produced) * m_channels, target + size_t(n) * m_channels, 0.f);
            m_sourcePosition += double(n) / m_rate;
        } else {
            m_stretcher.process(target, n, segment.sourceTimeScale,
                                [this](float *buffer, int count) {
                                    return m_activeSource->read(buffer, count);
                                });
            m_sourcePosition += double(n) * segment.sourceTimeScale / m_rate;
        }
        m_cursor += n;
        done += n;
    }
}

TimelineAudioMixRenderer::TimelineAudioMixRenderer(int sampleRate, int channels)
    : m_rate(std::max(sampleRate, 1)), m_channels(std::max(channels, 1)),
      m_micProcessor(1.0f, m_rate) {}

void TimelineAudioMixRenderer::setTracks(std::unique_ptr<TimelineAudioTrackRenderer> systemAudio,
                                         std::unique_ptr<TimelineAudioTrackRenderer> microphone) {
    m_system = std::move(systemAudio);
    m_microphone = std::move(microphone);
    seek(double(m_cursor) / m_rate);
}

void TimelineAudioMixRenderer::setAudioClips(std::vector<TimelineAudioClipTrack> clips) {
    std::lock_guard lock(m_mixMutex);
    m_clips.clear();
    m_clips.reserve(clips.size());
    for (auto &item : clips) {
        if (!item.source || item.clip.timing.duration <= 0)
            continue;
        m_clips.push_back(std::make_unique<ClipState>(std::move(item.clip), std::move(item.source),
                                                      item.calibrationGain, m_rate, m_channels));
    }
}

void TimelineAudioMixRenderer::setSpeechRanges(QVector<std::pair<double, double>> ranges) {
    std::lock_guard lock(m_mixMutex);
    m_speechRanges = SpeechActivityDetector::mergeRanges(std::move(ranges), 0.10);
}

void TimelineAudioMixRenderer::setInteractionSound(const InteractionSoundMix &mix,
                                                   QVector<InteractionSoundEvent> events) {
    std::lock_guard lock(m_mixMutex);
    m_interactionSoundMix = mix.clamped();
    m_interactionSoundEvents = std::move(events);
}

QVector<std::pair<double, double>> TimelineAudioMixRenderer::mapSourceRangesToTrack(
    const QVector<std::pair<double, double>> &sourceRanges,
    const TimelineCompositionTrack &track) {
    QVector<std::pair<double, double>> mapped;
    if (sourceRanges.isEmpty())
        return mapped;
    for (const auto &seg : track.segments()) {
        const double segSrcStart = seg.sourceStart;
        const double segSrcEnd = seg.sourceStart + seg.sourceDuration;
        const double scale = std::max(seg.sourceTimeScale, 1e-4);
        for (const auto &r : sourceRanges) {
            const double lo = std::max(r.first, segSrcStart);
            const double hi = std::min(r.second, segSrcEnd);
            if (hi <= lo)
                continue;
            const double outLo = seg.outputStart + (lo - segSrcStart) / scale;
            const double outHi = seg.outputStart + (hi - segSrcStart) / scale;
            if (outHi > outLo)
                mapped.push_back({outLo, outHi});
        }
    }
    return SpeechActivityDetector::mergeRanges(std::move(mapped), 0.15);
}

bool TimelineAudioMixRenderer::hasTracks() const {
    std::lock_guard lock(m_mixMutex);
    return m_system || m_microphone || !m_clips.empty() ||
           (m_interactionSoundMix.isActive() && !m_interactionSoundEvents.isEmpty());
}

void TimelineAudioMixRenderer::setMix(std::optional<TimelineAudioMix> mix) {
    std::lock_guard lock(m_mixMutex);
    m_mix = std::move(mix);
}

void TimelineAudioMixRenderer::setMicrophoneCalibrationGain(float gain) {
    std::lock_guard lock(m_mixMutex);
    m_micCalibrationGain = (std::isfinite(gain) && gain > 1.0f) ? gain : 1.0f;
    m_micProcessor.setGain(m_micCalibrationGain);
}

void TimelineAudioMixRenderer::seek(double outputTime) {
    m_cursor = frameAt(std::isfinite(outputTime) ? std::max(outputTime, 0.0) : 0, m_rate);
    m_micProcessor.reset();
    if (m_system)
        m_system->seek(double(m_cursor) / m_rate);
    if (m_microphone)
        m_microphone->seek(double(m_cursor) / m_rate);
    std::lock_guard lock(m_mixMutex);
    for (auto &c : m_clips) {
        c->active = false;
        c->stretcher.reset();
        c->processor.reset();
    }
}

double TimelineAudioMixRenderer::position() const {
    return double(m_cursor) / m_rate;
}

void TimelineAudioMixRenderer::render(float *out, int frames) {
    const size_t samples = size_t(frames) * m_channels;
    std::fill_n(out, samples, 0.f);
    std::optional<TimelineAudioMix> mix;
    float micCalibrationGain = 1.0f;
    {
        std::lock_guard lock(m_mixMutex);
        mix = m_mix;
        micCalibrationGain = m_micCalibrationGain;
    }
    m_scratch.resize(samples);
    const auto add = [&](TimelineAudioTrackRenderer *track, bool system) {
        if (!track)
            return;
        track->render(m_scratch.data(), frames);
        if (!system && micCalibrationGain > 1.001f)
            m_micProcessor.processInterleaved(m_scratch.data(), frames, m_channels);
        if (!mix)
            return;
        // Constant gain runs split exactly at segment start & end boundaries.
        int frame = 0;
        while (frame < frames) {
            const double time = double(m_cursor + frame) / m_rate;
            const float gain = system ? mix->systemGain(time) : mix->microphoneGain(time);
            qint64 next = m_cursor + frames;
            for (const auto &range : mix->ranges) {
                const qint64 startBoundary = frameAt(range.start, m_rate);
                if (startBoundary > m_cursor + frame) {
                    next = std::min(next, startBoundary);
                    break;
                }
                const qint64 endBoundary = frameAt(range.start + range.duration, m_rate);
                if (endBoundary > m_cursor + frame)
                    next = std::min(next, endBoundary);
            }
            const int end = int(next - m_cursor);
            for (size_t i = size_t(frame) * m_channels; i < size_t(end) * m_channels; ++i)
                out[i] += m_scratch[i] * gain;
            frame = end;
        }
    };
    add(m_system.get(), true);
    add(m_microphone.get(), false);

    // Mix independent AudioClips (detached video audio, BGM, SFX).
    {
        std::lock_guard lock(m_mixMutex);
        const qint64 blockStart = m_cursor;
        const qint64 blockEnd = m_cursor + frames;
        for (auto &c : m_clips) {
            if (c->clip.isMuted || c->clip.volume <= 1e-6) {
                c->active = false;
                continue;
            }
            const qint64 clipStart = frameAt(c->clip.timing.startTime, m_rate);
            const qint64 clipEnd = frameAt(c->clip.timing.endTime(), m_rate);
            const qint64 overlapStart = std::max(blockStart, clipStart);
            const qint64 overlapEnd = std::min(blockEnd, clipEnd);
            if (overlapStart >= overlapEnd) {
                c->active = false;
                continue;
            }
            const int offsetFrames = int(overlapStart - blockStart);
            const int countFrames = int(overlapEnd - overlapStart);
            const double rate =
                (std::isfinite(c->clip.playbackRate) && c->clip.playbackRate > 0)
                    ? c->clip.playbackRate
                    : 1.0;
            const double expectedSrc =
                c->clip.sourceStart +
                (double(overlapStart) / m_rate - c->clip.timing.startTime) * rate;
            if (!c->active || std::abs(expectedSrc - c->sourcePosition) > 2.0 / m_rate) {
                c->source->seek(std::max(expectedSrc, 0.0));
                c->sourcePosition = std::max(expectedSrc, 0.0);
                c->stretcher.reset();
                c->active = true;
            }
            float *buf = m_scratch.data();
            if (isUnitScale(rate)) {
                const int got = std::clamp(c->source->read(buf, countFrames), 0, countFrames);
                std::fill(buf + size_t(got) * m_channels, buf + size_t(countFrames) * m_channels,
                          0.f);
                c->sourcePosition += double(countFrames) / m_rate;
            } else {
                c->stretcher.process(buf, countFrames, rate,
                                     [&c](float *b, int n) { return c->source->read(b, n); });
                c->sourcePosition += double(countFrames) * rate / m_rate;
            }
            if (c->calibrationGain > 1.001f)
                c->processor.processInterleaved(buf, countFrames, m_channels);
            const double fadeIn = std::max(c->clip.fadeIn, 0.0);
            const double fadeOut = std::max(c->clip.fadeOut, 0.0);
            const double dur = c->clip.timing.duration;
            const float baseVol = float(std::clamp(c->clip.volume, 0.0, 2.0));
            const bool ducks = c->clip.ducksUnderSpeech && !m_speechRanges.isEmpty();
            auto duckGainAt = [&](double t) -> float {
                if (!ducks)
                    return 1.0f;
                constexpr double kRamp = 0.18;
                constexpr float kDuckFloor = 0.25f;
                float best = 1.0f;
                for (const auto &[s0, s1] : m_speechRanges) {
                    if (t >= s0 && t <= s1)
                        return kDuckFloor;
                    if (t >= s0 - kRamp && t < s0) {
                        const float u = float((s0 - t) / kRamp);
                        best = std::min(best, kDuckFloor + (1.0f - kDuckFloor) * u);
                    } else if (t > s1 && t <= s1 + kRamp) {
                        const float u = float((t - s1) / kRamp);
                        best = std::min(best, kDuckFloor + (1.0f - kDuckFloor) * u);
                    }
                }
                return best;
            };
            for (int f = 0; f < countFrames; ++f) {
                const double outT = double(overlapStart + f) / m_rate;
                const double localT = outT - c->clip.timing.startTime;
                float env = 1.0f;
                if (fadeIn > 1e-4 && localT < fadeIn)
                    env *= float(std::clamp(localT / fadeIn, 0.0, 1.0));
                if (fadeOut > 1e-4 && dur - localT < fadeOut)
                    env *= float(std::clamp((dur - localT) / fadeOut, 0.0, 1.0));
                const float g = baseVol * env * duckGainAt(outT);
                const size_t dst = size_t(offsetFrames + f) * m_channels;
                const size_t src = size_t(f) * m_channels;
                for (int ch = 0; ch < m_channels; ++ch)
                    out[dst + ch] += buf[src + ch] * g;
            }
        }
    }

    InteractionSoundMix soundMix;
    QVector<InteractionSoundEvent> soundEvents;
    {
        std::lock_guard lock(m_mixMutex);
        soundMix = m_interactionSoundMix;
        soundEvents = m_interactionSoundEvents;
    }
    if (soundMix.isActive() && !soundEvents.isEmpty()) {
        InteractionSoundBank::mixIntoBuffer(out, frames, m_rate, m_channels,
                                            double(m_cursor) / double(m_rate), soundMix,
                                            soundEvents);
    }

    for (size_t i = 0; i < samples; ++i)
        out[i] = std::clamp(out[i], -1.f, 1.f);
    m_cursor += frames;
}
} // namespace dogsc
