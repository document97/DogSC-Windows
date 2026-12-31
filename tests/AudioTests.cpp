// Output-clock audio: composition inserts and gaps, joins, pitch-preserving
// retiming and the preview/export mix, against synthetic sources.
#include "editor/TimelineAudio.h"
#include <QtTest>
#include <cmath>
#include <numbers>
using namespace dogsc;
namespace {
constexpr int rate = 48000;
// Mono samples generated from the file clock.
class SyntheticSource final : public AudioSampleSource {
  public:
    std::function<float(double)> signal;
    double duration;
    double position = 0;
    int seeks = 0;
    SyntheticSource(std::function<float(double)> s, double d) : signal(std::move(s)), duration(d) {}
    void seek(double time) override {
        position = time;
        ++seeks;
    }
    int read(float *out, int frames) override {
        int produced = 0;
        for (; produced < frames; ++produced) {
            const double time = position + double(produced) / rate;
            if (time >= duration)
                break;
            out[produced] = signal(time);
        }
        position += double(produced) / rate;
        return produced;
    }
};
TimelineCompositionTrack track(QVector<TimelineCompositionSegment> segments) {
    return TimelineCompositionTrack(TimelineMediaPlan(TimelineMap(100)), 0, std::move(segments));
}
std::vector<float> render(TimelineAudioTrackRenderer &renderer, double seconds, int block = 480) {
    std::vector<float> out(size_t(std::llround(seconds * rate)));
    for (size_t at = 0; at < out.size(); at += block)
        renderer.render(out.data() + at, int(std::min<size_t>(block, out.size() - at)));
    return out;
}
// Frequency from rising zero crossings over [from, to) seconds.
double frequency(const std::vector<float> &samples, double from, double to) {
    int crossings = 0;
    double first = -1, last = -1;
    for (size_t i = size_t(from * rate) + 1; i < size_t(to * rate); ++i)
        if (samples[i - 1] < 0 && samples[i] >= 0) {
            const double t = double(i) / rate;
            if (first < 0)
                first = t;
            last = t;
            ++crossings;
        }
    return crossings > 1 ? (crossings - 1) / (last - first) : 0;
}
} // namespace

class AudioTests : public QObject {
    Q_OBJECT
  private slots:
    void insertsGapsAndJoinsFollowTheOutputClock() {
        // The sample value is the file time / 100, so positions are visible.
        auto source = std::make_unique<SyntheticSource>([](double t) { return float(t / 100); }, 50);
        auto *raw = source.get();
        TimelineAudioTrackRenderer renderer(
            track({{"a", 0, 1, 2, 1, 1}, {"b", 1, 1, 3, 1, 1}, {"c", 2.5, 1, 10, 1, 1}}),
            std::move(source), rate, 1);
        const auto out = render(renderer, 4);
        const auto at = [&](double time) { return out[size_t(std::llround(time * rate))]; };
        QCOMPARE(at(0.5), float(2.5 / 100));
        QCOMPARE(at(1.5), float(3.5 / 100)); // a continuous join is not re-seeked
        QCOMPARE(at(2.2), 0.f);              // gap
        QVERIFY(std::abs(at(3) - float(10.5 / 100)) < 1e-6f);
        QCOMPARE(at(3.7), 0.f); // after the last insert
        QCOMPARE(raw->seeks, 2);
        // Seeking lands inside a segment at the matching file time.
        renderer.seek(2.75);
        float sample = 0;
        renderer.render(&sample, 1);
        QVERIFY(std::abs(sample - float(10.25 / 100)) < 1e-6f);
        QCOMPARE(renderer.position(), 2.75 + 1.0 / rate);
    }
    void retimedSlicesKeepPitchAndConsumeTheScaledSource() {
        for (const double scale : {2.0, 0.5, 1.5}) {
            auto source = std::make_unique<SyntheticSource>(
                [](double t) { return float(std::sin(2 * std::numbers::pi * 440 * t) * .5); }, 60);
            auto *raw = source.get();
            const double output = 2;
            TimelineAudioTrackRenderer renderer(track({{"a", 0, output, 1, output * scale, scale}}),
                                                std::move(source), rate, 1);
            const auto out = render(renderer, output);
            const double measured = frequency(out, .2, 1.8);
            QVERIFY2(std::abs(measured - 440) < 6,
                     qPrintable(QString("scale %1 measured %2 Hz").arg(scale).arg(measured)));
            // The stretcher reads ahead by at most a window and its search.
            const double consumed = raw->position - 1;
            QVERIFY2(std::abs(consumed - output * scale) < .06,
                     qPrintable(QString("scale %1 consumed %2 s").arg(scale).arg(consumed)));
            // Steady level: no dropouts after the first window.
            float minimumPeak = 1;
            for (double from = .1; from < 1.9; from += .05) {
                float peak = 0;
                for (size_t i = size_t(from * rate); i < size_t((from + .05) * rate); ++i)
                    peak = std::max(peak, std::abs(out[i]));
                minimumPeak = std::min(minimumPeak, peak);
            }
            QVERIFY2(minimumPeak > .35, qPrintable(QString("scale %1 dipped to %2").arg(scale).arg(minimumPeak)));
        }
    }
    void mixAppliesSegmentGainsExactlyAndClamps() {
        const auto constant = [](float value) {
            return std::make_unique<SyntheticSource>([value](double) { return value; }, 100);
        };
        const auto segments = QVector<TimelineCompositionSegment>{{"a", 0, 1, 0, 1, 1},
                                                                  {"b", 1, 1, 1, 1, 1}};
        TimelineAudioMixRenderer mixer(rate, 1);
        mixer.setTracks(std::make_unique<TimelineAudioTrackRenderer>(track(segments), constant(.5f),
                                                                     rate, 1),
                        std::make_unique<TimelineAudioTrackRenderer>(track(segments), constant(.25f),
                                                                     rate, 1));
        // Without a mix there is nothing to hear.
        std::vector<float> out(size_t(rate) * 2);
        mixer.render(out.data(), 480);
        QCOMPARE(out[0], 0.f);
        TimelineAudioMix mix;
        mix.hasSystemAudio = mix.hasMicrophone = true;
        mix.systemVolume = 1;
        mix.microphoneVolume = 1;
        mix.ranges = {{"a", 0, 1, .8f, 1}, {"b", 1, 1, .2f, 0}};
        mixer.setMix(mix);
        mixer.seek(0);
        for (size_t at = 0; at < out.size(); at += 1000)
            mixer.render(out.data() + at, int(std::min<size_t>(1000, out.size() - at)));
        QCOMPARE(out[0], .5f * .8f + .25f);
        QCOMPARE(out[size_t(rate) - 1], .5f * .8f + .25f);
        QCOMPARE(out[size_t(rate)], .5f * .2f); // the boundary frame switches
        QCOMPARE(mixer.position(), 2.0);
        // Loud inputs are clamped, never wrapped.
        mix.ranges = {{"a", 0, 2, 3, 3}};
        mixer.setMix(mix);
        mixer.seek(0);
        mixer.render(out.data(), 10);
        QCOMPARE(out[5], 1.f);
    }
    void vocalLoudnessAnalyzerAndSoftKneeLimiter() {
        auto makeTone = [](float amplitude, int frames) {
            std::vector<float> s(static_cast<size_t>(frames), 0.0f);
            for (int i = 0; i < frames; ++i)
                s[size_t(i)] = amplitude * std::sin(float(2.0 * std::numbers::pi * 1000.0 * i / rate));
            return s;
        };
        // Short click (< 1.1 s / < 8 audible blocks) is ignored and stays unity.
        const auto shortClick = makeTone(0.04f, rate / 2);
        const auto shortProfile = AudioLoudnessAnalyzer::analyze48kStereoSamples(shortClick, shortClick);
        QVERIFY(!shortProfile.hasAudibleProgramAudio);
        QCOMPARE(shortProfile.calibrationGain, 1.0f);

        // Quiet vocal (~ -28 LUFS, 2 s): lifted toward -16 LUFS.
        const auto quiet = makeTone(0.04f, rate * 2);
        const auto quietProfile = AudioLoudnessAnalyzer::analyze48kStereoSamples(quiet, quiet);
        QVERIFY(quietProfile.hasAudibleProgramAudio);
        QVERIFY(quietProfile.integratedLUFS.has_value());
        QVERIFY(quietProfile.calibrationGain > 2.0f);
        QVERIFY(quietProfile.calibrationGain <= float(std::pow(10.0, 14.0 / 20.0)) + 1e-3f);

        // Very quiet speech still above -42 LUFS floor: capped at +14 dB (~5.01x).
        const auto veryQuiet = makeTone(0.012f, rate * 2);
        const auto veryQuietProfile =
            AudioLoudnessAnalyzer::analyze48kStereoSamples(veryQuiet, veryQuiet);
        QVERIFY(veryQuietProfile.hasAudibleProgramAudio);
        QVERIFY(std::abs(veryQuietProfile.calibrationGain - float(std::pow(10.0, 14.0 / 20.0))) < 0.05f);

        // Already loud signal (> -16 LUFS): lift-only policy leaves gain at unity.
        const auto loud = makeTone(0.5f, rate * 2);
        const auto loudProfile = AudioLoudnessAnalyzer::analyze48kStereoSamples(loud, loud);
        QVERIFY(loudProfile.hasAudibleProgramAudio);
        QCOMPARE(loudProfile.calibrationGain, 1.0f);

        // Silence / noise floor below -42 LUFS: never boosts room hiss.
        const std::vector<float> silence(size_t(rate) * 2, 0.0f);
        const auto silentProfile = AudioLoudnessAnalyzer::analyze48kStereoSamples(silence, silence);
        QVERIFY(!silentProfile.hasAudibleProgramAudio);
        QCOMPARE(silentProfile.calibrationGain, 1.0f);

        // Soft-knee limiter protects peaks at or below -1.5 dBFS ceiling.
        AudioSourceProcessor limiter(4.0f, rate);
        std::vector<float> stereo(size_t(rate / 2) * 2);
        for (int i = 0; i < rate / 2; ++i) {
            const float v = 0.5f * std::sin(float(2.0 * std::numbers::pi * 440.0 * i / rate));
            stereo[size_t(i) * 2] = v;
            stereo[size_t(i) * 2 + 1] = v;
        }
        limiter.processInterleaved(stereo.data(), rate / 2, 2);
        float maxSample = 0.0f;
        for (float v : stereo)
            maxSample = std::max(maxSample, std::abs(v));
        QVERIFY2(maxSample <= AudioSourceProcessor::ceiling + 1e-4f,
                 qPrintable(QString("peak exceeded ceiling: %1").arg(maxSample)));

        // Mixer applies calibration gain only to microphone, not system audio.
        const auto constant = [](float value) {
            return std::make_unique<SyntheticSource>([value](double) { return value; }, 10);
        };
        const auto segs = QVector<TimelineCompositionSegment>{{"a", 0, 2, 0, 2, 1}};
        TimelineAudioMixRenderer mixer(rate, 1);
        mixer.setTracks(std::make_unique<TimelineAudioTrackRenderer>(track(segs), constant(0.1f),
                                                                     rate, 1),
                        std::make_unique<TimelineAudioTrackRenderer>(track(segs), constant(0.05f),
                                                                     rate, 1));
        mixer.setMicrophoneCalibrationGain(3.0f);
        TimelineAudioMix mix;
        mix.hasSystemAudio = mix.hasMicrophone = true;
        mix.systemVolume = 1.0f;
        mix.microphoneVolume = 1.0f;
        mix.ranges = {{"a", 0, 2, 1.0f, 1.0f}};
        mixer.setMix(mix);
        mixer.seek(0);
        std::vector<float> rendered(256);
        mixer.render(rendered.data(), 256);
        // 0.1 (system) + 0.05 * 3.0 (calibrated mic, well below knee) = 0.25
        QVERIFY(std::abs(rendered[100] - 0.25f) < 1e-4f);
    }

    void detachedAudioSuppressesPrimaryAndAudioClipsMixWithFades() {
        const int sr = 48000;
        const auto constant = [](float value) {
            return std::make_unique<SyntheticSource>([value](double) { return value; }, 10);
        };
        const QString segId = QStringLiteral("00000000-0000-4000-8000-000000000001");
        TimelineMap map(4.0);
        const auto segs = QVector<TimelineCompositionSegment>{{segId, 0, 4, 0, 4, 1}};
        TimelineCompositionBundle bundle{track(segs), track(segs), std::nullopt, std::nullopt};

        // Mark primary segment as audio-detached -> timelineAudioMix suppresses system & mic to 0.
        QMap<QString, PrimarySegmentAudioOverrides> overrides;
        overrides[segId].videoAudio = VideoAudioAttachment{
            VideoAudioAttachment::Mode::detached,
            QStringLiteral("00000000-0000-4000-8000-000000000099"),
            {}};
        AudioStyle style;
        style.systemVolume = 1.0;
        const auto mix = timelineAudioMix(bundle, map, style, overrides);
        QVERIFY(mix.has_value());
        QCOMPARE(mix->systemGain(1.0), 0.0f);

        // Independent AudioClip renders at [1.0, 3.0) with volume=0.5 and 0.5s fade-in.
        TimelineAudioMixRenderer mixer(sr, 1);
        mixer.setTracks(std::make_unique<TimelineAudioTrackRenderer>(track(segs), constant(0.4f),
                                                                     sr, 1),
                        nullptr);
        mixer.setMix(mix);

        AudioClip clip;
        clip.timing = OverlayTiming{1.0, 2.0};
        clip.sourcePath = QStringLiteral("synthetic.wav");
        clip.volume = 0.5;
        clip.fadeIn = 0.5;
        clip.fadeOut = 0.0;
        std::vector<TimelineAudioClipTrack> clips;
        clips.push_back({clip, constant(0.6f), 1.0f});
        mixer.setAudioClips(std::move(clips));

        // Before clip starts (t=0.25s): detached primary is silent.
        mixer.seek(0.25);
        std::vector<float> buf(128);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64]) < 1e-5f);

        // Mid fade-in (t=1.25s -> 50% fade * 0.5 volume * 0.6 sample = 0.15).
        mixer.seek(1.25);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[0] - 0.15f) < 1e-3f);

        // After fade-in (t=2.0s -> 1.0 * 0.5 * 0.6 = 0.30).
        mixer.seek(2.0);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.30f) < 1e-3f);
    }

    void speechDuckingReducesBackgroundAudioDuringSubtitles() {
        const int sr = 48000;
        const auto constant = [](float value) {
            return std::make_unique<SyntheticSource>([value](double) { return value; }, 10);
        };
        TimelineAudioMixRenderer mixer(sr, 1);
        mixer.setSpeechRanges({{1.0, 2.0}});

        AudioClip ducked;
        ducked.timing = OverlayTiming{0.0, 4.0};
        ducked.sourcePath = QStringLiteral("bgm.wav");
        ducked.volume = 1.0;
        ducked.ducksUnderSpeech = true;
        std::vector<TimelineAudioClipTrack> tracks;
        tracks.push_back({ducked, constant(0.8f), 1.0f});
        mixer.setAudioClips(std::move(tracks));

        std::vector<float> buf(128);
        // Outside speech (t=0.2s): full 0.80.
        mixer.seek(0.2);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.80f) < 1e-3f);

        // Well inside speech (t=1.5s, past 180ms ramp): ducked to 0.25x = 0.20.
        mixer.seek(1.5);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.20f) < 1e-2f);

        // After speech ends (t=2.5s, past 180ms ramp-back): restored to 0.80.
        mixer.seek(2.5);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.80f) < 1e-3f);

        // Non-ducking clip remains unaffected during speech.
        AudioClip normal = ducked;
        normal.ducksUnderSpeech = false;
        std::vector<TimelineAudioClipTrack> normalTracks;
        normalTracks.push_back({normal, constant(0.8f), 1.0f});
        mixer.setAudioClips(std::move(normalTracks));
        mixer.seek(1.5);
        mixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.80f) < 1e-3f);

        // Real VAD speech activity detection from PCM waveform (no subtitles needed).
        std::vector<float> micPcm(size_t(sr) * 4 * 2, 0.0f);
        for (int i = sr; i < sr * 2 + sr / 2; ++i) {
            const float s = 0.25f * std::sin(float(2.0 * std::numbers::pi * 300.0 * i / sr));
            micPcm[size_t(i) * 2] = s;
            micPcm[size_t(i) * 2 + 1] = s;
        }
        const auto vadRanges =
            SpeechActivityDetector::detectFromInterleaved(micPcm.data(), sr * 4, 2, sr);
        QCOMPARE(vadRanges.size(), 1);
        QVERIFY(vadRanges.first().first <= 1.05);
        QVERIFY(vadRanges.first().second >= 2.45);

        // Map VAD ranges onto a 2x sped-up segment and verify mixer ducks at output [0.5, 1.25].
        const auto fastTrack = track({{"seg", 0.0, 2.0, 0.0, 4.0, 2.0}});
        const auto mapped = TimelineAudioMixRenderer::mapSourceRangesToTrack(vadRanges, fastTrack);
        QCOMPARE(mapped.size(), 1);
        QVERIFY(mapped.first().first <= 0.55);
        QVERIFY(mapped.first().second >= 1.20);

        TimelineAudioMixRenderer vadMixer(sr, 1);
        std::vector<TimelineAudioClipTrack> vadTracks;
        vadTracks.push_back({ducked, constant(0.8f), 1.0f});
        vadMixer.setAudioClips(std::move(vadTracks));
        vadMixer.setSpeechRanges(mapped);
        vadMixer.seek(0.9);
        vadMixer.render(buf.data(), 128);
        QVERIFY(std::abs(buf[64] - 0.20f) < 1e-2f);
    }

    void interactionSoundPcmMixingAndZeroCostBypass() {
        // Verify bundled 24 kHz PCM banks load cleanly and produce real waveform bars.
        const auto &walnut = InteractionSoundBank::takesForKey(QStringLiteral("typing.walnut"));
        const auto &quiet = InteractionSoundBank::takesForKey(QStringLiteral("click.quiet"));
        const auto &bass = InteractionSoundBank::takesForKey(QStringLiteral("motion.bass.push"));
        QVERIFY(!walnut.isEmpty());
        QVERIFY(!quiet.isEmpty());
        QVERIFY(!bass.isEmpty());
        QVERIFY(!InteractionSoundBank::wavBytesForVoice(QStringLiteral("typing.walnut")).isEmpty());
        const auto bars = InteractionSoundBank::waveformPreviewBars(QStringLiteral("typing.walnut"), 16);
        QCOMPARE(bars.size(), 16);

        InteractionSoundMix activeMix;
        activeMix.typingEnabled = true;
        activeMix.typing = InteractionSoundMix::Typing::walnut;
        activeMix.typingVolume = 0.8;
        QVector<InteractionSoundEvent> events = {
            InteractionSoundEvent{0.10, InteractionSoundEventKind::typing, 1.0},
        };

        // 1. Active mix produces non-zero audio around t = 0.10s.
        TimelineAudioMixRenderer mixer(48000, 2);
        mixer.setInteractionSound(activeMix, events);
        QVERIFY(mixer.hasTracks());
        std::vector<float> buf(48000 / 2 * 2, 0.0f); // 0.5s stereo
        mixer.seek(0.0);
        mixer.render(buf.data(), 48000 / 2);
        float maxAbs = 0.0f;
        for (float s : buf)
            maxAbs = std::max(maxAbs, std::abs(s));
        QVERIFY(maxAbs > 1e-3f);

        // 2. When disabled (default mix), mixer is zero-cost identity (exact zeros).
        TimelineAudioMixRenderer offMixer(48000, 2);
        offMixer.setInteractionSound(InteractionSoundMix{}, events);
        QVERIFY(!offMixer.hasTracks());
        std::vector<float> offBuf(4096 * 2, 0.0f);
        offMixer.seek(0.0);
        offMixer.render(offBuf.data(), 4096);
        float offMax = 0.0f;
        for (float s : offBuf)
            offMax = std::max(offMax, std::abs(s));
        QCOMPARE(offMax, 0.0f);
    }

    void phase14SpeedTransitionAudioAndCameraClockContract() {
        // 1. 2.0x sped-up segment followed by 1.0x normal-speed segment must render
        //    exact continuous 1.0x sine wave samples without WSOLA bleed or phase offset.
        constexpr int sr = 48000;
        constexpr double freq = 440.0;
        struct SineSource final : AudioSampleSource {
            qint64 pos = 0;
            void seek(double fileTime) override {
                pos = std::llround(std::max(0.0, fileTime) * sr);
            }
            int read(float *out, int frames) override {
                for (int i = 0; i < frames; ++i) {
                    const double t = double(pos + i) / double(sr);
                    out[i] = float(std::sin(2.0 * 3.14159265358979323846 * freq * t));
                }
                pos += frames;
                return frames;
            }
        };

        // Segment 0: output [0..1.0s] plays source [0..2.0s] at 2.0x
        // Segment 1: output [1.0..2.0s] plays source [2.0..3.0s] at 1.0x
        TimelineAudioTrackRenderer renderer(
            track({{"fast", 0.0, 1.0, 0.0, 2.0, 2.0}, {"normal", 1.0, 1.0, 2.0, 1.0, 1.0}}),
            std::make_unique<SineSource>(), sr, 1);
        std::vector<float> out(sr * 2, 0.0f);
        // Render in 512-frame blocks right across the 1.0s boundary (2.0x -> 1.0x).
        for (int offset = 0; offset < sr * 2; offset += 512) {
            const int n = std::min(512, sr * 2 - offset);
            renderer.render(out.data() + offset, n);
        }
        // Every sample in the 1.0x segment [1.0..2.0s] must match sin(2*pi*440*(2.0 + dt)) exactly.
        double maxErr = 0.0;
        for (int i = 0; i < sr; ++i) {
            const double expected =
                std::sin(2.0 * 3.14159265358979323846 * freq * (2.0 + double(i) / double(sr)));
            maxErr = std::max(maxErr, std::abs(double(out[sr + i]) - expected));
        }
        QVERIFY2(maxErr < 1e-4, qPrintable(QString::number(maxErr)));

        // 2. ProjectTimelineMediaPlan cameraClockTransition auto-anchor clamps free-running
        //    camera clock cleanly without mutating MediaReference::syncAnchors.
        MediaManifest manifest;
        manifest.screen.relativePath = QStringLiteral("media/screen.mp4");
        MediaReference cam;
        cam.relativePath = QStringLiteral("media/camera.mp4");
        cam.startOffset = 0.0;
        cam.sourceStartTime = 0.0;
        cam.sourceEndTime = 12.0; // host stop > actual camera file end (10.0s) by 2.0s (<= 10s)
        manifest.camera = cam;

        const MediaTimeRange primaryRange = *MediaTimeRange::create(0.0, 12.0);
        const MediaTimeRange cameraRange = *MediaTimeRange::create(0.0, 10.0);
        ProjectTimelineMediaPlan plan(std::nullopt, manifest, primaryRange, std::nullopt,
                                      cameraRange, std::nullopt, {}, {}, 8.0);
        QVERIFY(manifest.camera->syncAnchors.isEmpty()); // authored reference untouched
        QVERIFY(plan.camera.has_value());
        // Before transition (t = 4.0s): 1:1 mapping -> sourceTime == 4.0s.
        const auto tBefore = plan.camera->sourceTime(4.0);
        QVERIFY(tBefore.has_value());
        QVERIFY(std::abs(*tBefore - 4.0) < 1e-3);
        // Near end (t = 11.9s): smoothly clamped inside [0..10.0s] instead of dropping out at 10.0s!
        const auto tLate = plan.camera->sourceTime(11.9);
        QVERIFY(tLate.has_value());
        QVERIFY(*tLate > 8.0 && *tLate <= 10.0 + 1e-4);
    }

    void interactionSoundBankPointerStabilityAcrossAllKeys() {
        const QStringList keys = {
            QStringLiteral("typing.felt"),           QStringLiteral("typing.walnut"),
            QStringLiteral("typing.laptop"),         QStringLiteral("typing.typewriter"),
            QStringLiteral("click.quiet"),           QStringLiteral("click.crisp"),
            QStringLiteral("click.trackpad"),        QStringLiteral("motion.bass.push"),
            QStringLiteral("motion.bass.release"),   QStringLiteral("motion.original.push"),
            QStringLiteral("motion.original.release"),
        };
        const auto &firstRef = InteractionSoundBank::takesForKey(keys.first());
        const auto *firstPtr = &firstRef;
        QVERIFY(!firstRef.isEmpty());
        for (const QString &key : keys) {
            const auto &takes = InteractionSoundBank::takesForKey(key);
            QVERIFY2(!takes.isEmpty(), qPrintable(key));
        }
        QCOMPARE(&InteractionSoundBank::takesForKey(keys.first()), firstPtr);
    }
};
QTEST_GUILESS_MAIN(AudioTests)
#include "AudioTests.moc"
