// Output-clock audio for preview and export: what an AVMutableComposition
// audio track, its scaleTimeRange (timeDomain pitch algorithm) and the
// AVAudioMix do on Apple platforms. Platforms only supply decoded PCM.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "AudioLoudness.h"
#include "TimelineComposition.h"
#include "core/InteractionSound.h"
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
namespace dogsc {
// One decoded audio stream on its file's own clock, as interleaved float
// frames at the renderer's sample rate and channel count.
class AudioSampleSource {
  public:
    virtual ~AudioSampleSource() = default;
    virtual void seek(double fileTime) = 0;
    // Returns the frames produced; fewer than requested means end of media.
    virtual int read(float *interleaved, int frames) = 0;
};

// Pitch-preserving time scaling (WSOLA): 1024-frame Hann windows at 50%
// overlap, the analysis position searched within +-256 frames for the best
// continuation of the previous window.
class AudioTimeStretcher {
  public:
    AudioTimeStretcher(int channels, int windowFrames = 1024, int toleranceFrames = 256);
    void reset();
    // Writes `frames` output frames, consuming input at `scale` input frames
    // per output frame. `pull` fills up to n frames and returns how many.
    void process(float *out, int frames, double scale,
                 const std::function<int(float *, int)> &pull);

  private:
    void synthesize(double scale, const std::function<int(float *, int)> &pull);
    bool ensureInput(qint64 endFrame, const std::function<int(float *, int)> &pull);
    float sample(qint64 frame, int channel) const;

    int m_channels, m_window, m_hop, m_tolerance;
    std::vector<float> m_hann;
    std::vector<float> m_input; // interleaved, starting at m_inputBase
    qint64 m_inputBase = 0;
    bool m_inputEnded = false;
    double m_analysis = 0;
    qint64 m_previous = 0;
    bool m_started = false;
    std::vector<float> m_overlap; // second half of the previous window
    std::vector<float> m_ready;   // synthesized frames not yet returned
    size_t m_readyOffset = 0;
};

// One composition track rendered on the output clock: inserted ranges,
// silence in gaps, retimed slices through the stretcher.
class TimelineAudioTrackRenderer {
  public:
    using SourceFactory = std::function<std::unique_ptr<AudioSampleSource>(const QString &path)>;
    TimelineAudioTrackRenderer(TimelineCompositionTrack track,
                               std::unique_ptr<AudioSampleSource> source, int sampleRate,
                               int channels, SourceFactory overrideFactory = {});
    void seek(double outputTime);
    // Overwrites `frames` frames at the cursor and advances it.
    void render(float *out, int frames);
    double position() const;

  private:
    AudioSampleSource *sourceFor(const TimelineCompositionSegment &);
    void enter(const TimelineCompositionSegment &, qint64 frame);
    TimelineCompositionTrack m_track;
    std::unique_ptr<AudioSampleSource> m_source;
    SourceFactory m_overrideFactory;
    QHash<QString, std::shared_ptr<AudioSampleSource>> m_overrideSources;
    AudioSampleSource *m_activeSource = nullptr;
    int m_rate, m_channels;
    qint64 m_cursor = 0;
    int m_segment = -1;            // segment the source is positioned in
    double m_sourcePosition = 0;   // file time the source will read next
    AudioTimeStretcher m_stretcher;
};

// An independent timeline AudioClip (detached audio, BGM, SFX) rendered on the output clock.
struct TimelineAudioClipTrack {
    AudioClip clip;
    std::unique_ptr<AudioSampleSource> source;
    float calibrationGain = 1.0f;
};

// System audio plus microphone plus AudioClips with the preview/export mix applied.
// The mix and audio clips can be replaced from another thread while rendering.
class TimelineAudioMixRenderer {
  public:
    TimelineAudioMixRenderer(int sampleRate, int channels);
    void setTracks(std::unique_ptr<TimelineAudioTrackRenderer> systemAudio,
                   std::unique_ptr<TimelineAudioTrackRenderer> microphone);
    void setAudioClips(std::vector<TimelineAudioClipTrack> clips);
    void setSpeechRanges(QVector<std::pair<double, double>> ranges);
    void setInteractionSound(const InteractionSoundMix &mix,
                             QVector<InteractionSoundEvent> events);
    void setMix(std::optional<TimelineAudioMix>);
    void setMicrophoneCalibrationGain(float gain);
    void seek(double outputTime);
    void render(float *out, int frames);
    double position() const;
    int sampleRate() const {
        return m_rate;
    }
    int channels() const {
        return m_channels;
    }
    bool hasTracks() const;

    static QVector<std::pair<double, double>>
    mapSourceRangesToTrack(const QVector<std::pair<double, double>> &sourceRanges,
                           const TimelineCompositionTrack &track);

  private:
    struct ClipState {
        AudioClip clip;
        std::unique_ptr<AudioSampleSource> source;
        float calibrationGain = 1.0f;
        AudioTimeStretcher stretcher;
        AudioSourceProcessor processor;
        bool active = false;
        double sourcePosition = 0;
        ClipState(AudioClip c, std::unique_ptr<AudioSampleSource> s, float gain, int rate,
                  int channels)
            : clip(std::move(c)), source(std::move(s)), calibrationGain(gain),
              stretcher(channels), processor(gain, rate) {}
    };
    int m_rate, m_channels;
    qint64 m_cursor = 0;
    std::unique_ptr<TimelineAudioTrackRenderer> m_system, m_microphone;
    std::vector<float> m_scratch;
    mutable std::mutex m_mixMutex;
    std::optional<TimelineAudioMix> m_mix;
    float m_micCalibrationGain = 1.0f;
    AudioSourceProcessor m_micProcessor;
    std::vector<std::unique_ptr<ClipState>> m_clips;
    QVector<std::pair<double, double>> m_speechRanges;
    InteractionSoundMix m_interactionSoundMix;
    QVector<InteractionSoundEvent> m_interactionSoundEvents;
};
} // namespace dogsc
