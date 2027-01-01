#include "PlaybackEngine.h"
#include "MediaAnalyzer.h"
#include "MfByteStreamUtil.h"
#include "TimelinePreviewMedia.h"
#include "VideoReader.h"
#include "core/IsoMediaTracks.h"
#include "storage/ProjectMediaExchange.h"
#include <QCoreApplication>
#include <QPointer>
#include <QTimer>
#include <QTransform>
#include <audioclient.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
namespace {
// Engine objects move between worker threads; keep the process MTA alive.
void keepMultithreadedApartment() {
    static const bool kept = [] {
        CO_MTA_USAGE_COOKIE cookie{};
        return SUCCEEDED(CoIncrementMTAUsage(&cookie));
    }();
    (void)kept;
}
QSize displayPreviewMaxSize() {
    // Two-tier display-adaptive preview decode ceiling:
    // - Standard displays (< 3840 physical px long edge): 1920x1080 (1K tier)
    // - 4K/5K/6K/8K displays (>= 3840 physical px long edge): 3840x2160 (4K tier)
    DWORD maxPhysEdge = 0;
    auto checkMonitor = [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
        auto *best = reinterpret_cast<DWORD *>(lParam);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
                const DWORD edge = (std::max)(dm.dmPelsWidth, dm.dmPelsHeight);
                if (edge > *best)
                    *best = edge;
            }
        }
        return TRUE;
    };
    EnumDisplayMonitors(nullptr, nullptr, checkMonitor, reinterpret_cast<LPARAM>(&maxPhysEdge));
    return (maxPhysEdge >= 3840) ? QSize(3840, 2160) : QSize(1920, 1080);
}
struct MediaFoundationRuntime {
    MediaFoundationRuntime() {
        keepMultithreadedApartment();
        check_hresult(MFStartup(MF_VERSION));
    }
    ~MediaFoundationRuntime() {
        MFShutdown();
    }
};
constexpr DWORD firstAudioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
QTransform preferredTransform(const QString &path) {
    const auto probe = MediaAnalyzer::probe(path);
    if (!probe.video)
        return {};
    const auto &m = probe.video->transform;
    return QTransform(m[0], m[1], m[2], m[3], 0, 0);
}
QImage oriented(const QImage &image, const QTransform &transform) {
    return transform.isIdentity() ? image : image.transformed(transform, Qt::SmoothTransformation);
}
} // namespace

// MARK: - Audio source

struct MediaFoundationAudioSource::State {
    MediaFoundationRuntime runtime;
    com_ptr<IMFSourceReader> reader;
    int rate = 48000, channels = 2;
    qint64 mediaOffset = 0; // 100 ns, media to movie timeline
    std::vector<float> pending;
    size_t offset = 0;
    bool ended = false;
    std::optional<qint64> alignTo;

    bool decode() {
        while (true) {
            DWORD stream = 0, flags = 0;
            LONGLONG timestamp = 0;
            com_ptr<IMFSample> sample;
            check_hresult(reader->ReadSample(firstAudioStream, 0, &stream, &flags, &timestamp,
                                             sample.put()));
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("音频解码器报告错误");
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
                ended = true;
                return false;
            }
            if (!sample)
                continue;
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
            BYTE *bytes = nullptr;
            DWORD length = 0;
            check_hresult(buffer->Lock(&bytes, nullptr, &length));
            const size_t count = length / sizeof(float);
            std::vector<float> data(reinterpret_cast<float *>(bytes),
                                    reinterpret_cast<float *>(bytes) + count);
            buffer->Unlock();
            qint64 frames = qint64(count) / channels;
            data.resize(size_t(frames) * channels);
            const qint64 start = std::llround(double(timestamp + mediaOffset) / 1e7 * rate);
            if (alignTo) {
                // A seek lands on a packet boundary; trim or pad to the
                // exact requested frame.
                if (start + frames <= *alignTo)
                    continue;
                if (start < *alignTo) {
                    data.erase(data.begin(), data.begin() + (*alignTo - start) * channels);
                } else if (start > *alignTo) {
                    const qint64 silence = std::min<qint64>(start - *alignTo, rate);
                    data.insert(data.begin(), size_t(silence) * channels, 0.f);
                }
                alignTo.reset();
            }
            pending = std::move(data);
            offset = 0;
            return true;
        }
    }
};

MediaFoundationAudioSource::MediaFoundationAudioSource(const QString &path, int sampleRate,
                                                       int channels)
    : d(std::make_unique<State>()) {
    d->rate = std::max(sampleRate, 1);
    d->channels = std::max(channels, 1);
    check_hresult(openMfSourceReader(path, nullptr, d->reader.put()));
    check_hresult(
        d->reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE));
    check_hresult(d->reader->SetStreamSelection(firstAudioStream, TRUE));
    com_ptr<IMFMediaType> type;
    check_hresult(MFCreateMediaType(type.put()));
    type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, UINT32(d->rate));
    type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, UINT32(d->channels));
    type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
    type->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, UINT32(4 * d->channels));
    type->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, UINT32(4 * d->channels * d->rate));
    check_hresult(d->reader->SetCurrentMediaType(firstAudioStream, nullptr, type.get()));
    com_ptr<IMFMediaType> actual;
    check_hresult(d->reader->GetCurrentMediaType(firstAudioStream, actual.put()));
    if (MFGetAttributeUINT32(actual.get(), MF_MT_AUDIO_SAMPLES_PER_SECOND, 0) != UINT32(d->rate) ||
        MFGetAttributeUINT32(actual.get(), MF_MT_AUDIO_NUM_CHANNELS, 0) != UINT32(d->channels))
        throw std::runtime_error("无法转换音频格式");
    if (const auto tracks = readIsoMovieTracks(path))
        for (const auto &track : *tracks)
            if (track.kind == IsoMediaTrack::Kind::audio) {
                d->mediaOffset = std::llround(track.mediaToMovieOffset * 1e7);
                break;
            }
    d->alignTo = 0;
}

MediaFoundationAudioSource::~MediaFoundationAudioSource() = default;

void MediaFoundationAudioSource::seek(double fileTime) {
    const double safe = std::isfinite(fileTime) ? fileTime : 0;
    PROPVARIANT position{};
    position.vt = VT_I8;
    // Decode from a little earlier: a compressed frame decoded without its
    // predecessor (AAC MDCT overlap) is distorted. alignTo trims the preroll.
    constexpr double preroll = 0.1;
    // On the media timeline, so the priming packet before movie time zero
    // also warms the decoder.
    position.hVal.QuadPart =
        std::max<qint64>(std::llround((safe - preroll) * 1e7) - d->mediaOffset, 0);
    d->pending.clear();
    d->offset = 0;
    d->alignTo = std::llround(safe * d->rate);
    // Flush decoder state (including EOF / AAC overlap left by WSOLA lookahead)
    // before repositioning so post-speedup 1.0x playback starts clean.
    d->reader->Flush(firstAudioStream);
    // Media Foundation rejects positions past the end; that is simply the end.
    d->ended = FAILED(d->reader->SetCurrentPosition(GUID_NULL, position));
}

int MediaFoundationAudioSource::read(float *out, int frames) {
    int produced = 0;
    while (produced < frames) {
        const size_t available = (d->pending.size() - d->offset) / d->channels;
        if (available == 0) {
            if (d->ended || !d->decode())
                break;
            continue;
        }
        const int n = int(std::min<size_t>(available, size_t(frames - produced)));
        std::copy_n(d->pending.begin() + qint64(d->offset), size_t(n) * d->channels,
                    out + size_t(produced) * d->channels);
        d->offset += size_t(n) * d->channels;
        produced += n;
    }
    return produced;
}

// MARK: - WASAPI output

struct WasapiAudioOutput::State {
    com_ptr<IAudioClient> client;
    com_ptr<IAudioRenderClient> renderClient;
    com_ptr<IAudioClock> clock;
    HANDLE event = nullptr;
    UINT32 bufferFrames = 0;
    int rate = 48000, channels = 2;
    UINT64 frequency = 1;
    std::thread thread;
    std::atomic_bool stopping = false, running = false;
    std::vector<float> stereo;

    void fill(const Render &render, UINT32 frames) {
        if (frames == 0)
            return;
        BYTE *data = nullptr;
        check_hresult(renderClient->GetBuffer(frames, &data));
        stereo.resize(size_t(frames) * 2);
        render(stereo.data(), int(frames));
        auto *out = reinterpret_cast<float *>(data);
        for (UINT32 frame = 0; frame < frames; ++frame)
            for (int channel = 0; channel < channels; ++channel)
                out[size_t(frame) * channels + channel] =
                    channel < 2 ? stereo[size_t(frame) * 2 + channel]
                                : 0.f; // surround channels stay silent
        if (channels == 1)
            for (UINT32 frame = 0; frame < frames; ++frame)
                out[frame] = (stereo[size_t(frame) * 2] + stereo[size_t(frame) * 2 + 1]) / 2;
        check_hresult(renderClient->ReleaseBuffer(frames, 0));
    }
};

WasapiAudioOutput::WasapiAudioOutput() : d(std::make_unique<State>()) {
    keepMultithreadedApartment();
    com_ptr<IMMDeviceEnumerator> enumerator;
    check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), enumerator.put_void()));
    com_ptr<IMMDevice> device;
    check_hresult(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put()));
    check_hresult(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, d->client.put_void()));
    WAVEFORMATEX *format = nullptr;
    check_hresult(d->client->GetMixFormat(&format));
    struct Free {
        WAVEFORMATEX *f;
        ~Free() {
            CoTaskMemFree(f);
        }
    } free{format};
    const bool isFloat =
        format->wBitsPerSample == 32 &&
        (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
         (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
          reinterpret_cast<WAVEFORMATEXTENSIBLE *>(format)->SubFormat ==
              KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));
    if (!isFloat)
        throw std::runtime_error("音频设备的混音格式不受支持");
    d->rate = int(format->nSamplesPerSec);
    d->channels = int(format->nChannels);
    check_hresult(d->client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                        400000, 0, format, nullptr));
    check_hresult(d->client->GetBufferSize(&d->bufferFrames));
    d->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!d->event)
        throw std::runtime_error("无法创建音频事件");
    check_hresult(d->client->SetEventHandle(d->event));
    check_hresult(d->client->GetService(__uuidof(IAudioRenderClient), d->renderClient.put_void()));
    check_hresult(d->client->GetService(__uuidof(IAudioClock), d->clock.put_void()));
    check_hresult(d->clock->GetFrequency(&d->frequency));
}

WasapiAudioOutput::~WasapiAudioOutput() {
    stop();
    if (d->event)
        CloseHandle(d->event);
}

int WasapiAudioOutput::sampleRate() const {
    return d->rate;
}

bool WasapiAudioOutput::isRunning() const {
    return d->running;
}

void WasapiAudioOutput::start(Render render, double hostTime) {
    stop();
    d->client->Reset();
    // Prefill so the first audible frame is the anchor frame.
    d->fill(render, d->bufferFrames);
    d->stopping = false;
    d->running = true;
    d->thread = std::thread([this, render = std::move(render), hostTime] {
        using namespace std::chrono;
        const auto delay = duration<double>(hostTime - editorPlaybackUptime());
        if (delay.count() > 0)
            std::this_thread::sleep_for(std::min(delay, duration<double>(1)));
        try {
            check_hresult(d->client->Start());
            while (!d->stopping) {
                WaitForSingleObject(d->event, 100);
                if (d->stopping)
                    break;
                UINT32 padding = 0;
                check_hresult(d->client->GetCurrentPadding(&padding));
                d->fill(render, d->bufferFrames - padding);
            }
        } catch (...) {
            // A lost device leaves the transport on the host clock.
        }
        d->client->Stop();
    });
}

void WasapiAudioOutput::stop() {
    if (!d->thread.joinable())
        return;
    d->stopping = true;
    SetEvent(d->event);
    d->thread.join();
    d->running = false;
}

double WasapiAudioOutput::playedSeconds() const {
    if (!d->running)
        return 0;
    UINT64 position = 0;
    if (FAILED(d->clock->GetPosition(&position, nullptr)))
        return 0;
    return double(position) / double(d->frequency);
}

// MARK: - Video stream

namespace {
// Decodes one composition track ahead of the transport clock on its own
// thread. Seeks land an exact (or tolerance-bounded) picture first.
class VideoStream {
  public:
    using Landed = std::function<void(bool finished)>;
    VideoStream(QString path, TimelineCompositionTrack track, std::function<double()> clock,
                std::function<void(QString)> failed)
        : m_path(std::move(path)), m_track(std::move(track)), m_clock(std::move(clock)),
          m_failed(std::move(failed)) {
        m_thread = std::thread([this] { run(); });
    }
    ~VideoStream() {
        {
            std::lock_guard lock(m_mutex);
            m_stop = true;
        }
        m_changed.notify_all();
        m_thread.join();
    }
    void seek(double time, double tolerance, Landed landed) {
        {
            std::lock_guard lock(m_mutex);
            if (m_seek && m_seek->landed)
                m_superseded.push_back(std::move(m_seek->landed));
            m_seek = Command{time, tolerance, std::move(landed)};
        }
        m_changed.notify_all();
    }
    double lastLandedTime() const {
        return m_lastLandedTime.load(std::memory_order_relaxed);
    }
    void setPlaying(bool playing) {
        {
            std::lock_guard lock(m_mutex);
            m_playing = playing;
        }
        m_changed.notify_all();
    }
    std::optional<PlaybackVideoFrame> frame(double time) {
        std::lock_guard lock(m_mutex);
        bool dropped = false;
        while (m_frames.size() >= 2 && m_frames[1].outputTime <= time + 0.0005) {
            m_frames.pop_front();
            dropped = true;
        }
        if (dropped)
            m_changed.notify_all();
        if (m_frames.empty())
            return std::nullopt;
        return m_frames.front();
    }

  private:
    struct Command {
        double time = 0, tolerance = 0;
        Landed landed;
    };
    static constexpr double horizon = 0.40;
    static constexpr size_t queueLimit = 8;
    static constexpr size_t sharedQueueLimit = 6;

    bool needsMore() const {
        const size_t limit = m_useSharedGpu ? sharedQueueLimit : queueLimit;
        return m_playing && !m_exhausted && m_frames.size() < limit &&
               (m_frames.empty() || m_frames.back().outputTime < m_clock() + horizon);
    }
    // Pictures whose successor is already due are never shown; drop them even
    // when no renderer is pulling (a hidden or stalled canvas).
    void prune(double now) {
        while (m_frames.size() >= 2 && m_frames[1].outputTime <= now + 0.0005)
            m_frames.pop_front();
    }
    int segmentIndex(double outputTime) const {
        const auto &segments = m_track.segments();
        for (int index = 0; index < segments.size(); ++index)
            if (outputTime >= segments[index].outputStart - 1e-9 &&
                outputTime < segments[index].outputStart + segments[index].outputDuration)
                return index;
        return -1;
    }
    struct ReaderEntry {
        std::unique_ptr<VideoReader> reader;
        QTransform transform;
    };
    void switchReaderForSegment(int segIdx) {
        const auto &segments = m_track.segments();
        const QString targetPath =
            (segIdx >= 0 && segIdx < segments.size() && !segments[segIdx].sourcePathOverride.isEmpty())
                ? segments[segIdx].sourcePathOverride
                : m_path;
        if (targetPath == m_activePath && m_reader)
            return;
        auto it = m_readers.find(targetPath);
        if (it == m_readers.end()) {
            auto entry = std::make_shared<ReaderEntry>();
            entry->transform = preferredTransform(targetPath);
            entry->reader = std::make_unique<VideoReader>(targetPath);
            entry->reader->setMaxOutputSize(displayPreviewMaxSize());
            if (entry->transform.isIdentity())
                entry->reader->setSharedGpuOutputEnabled(true);
            it = m_readers.insert(targetPath, std::move(entry));
        }
        m_activePath = targetPath;
        m_reader = it.value()->reader.get();
        m_transform = it.value()->transform;
        m_useSharedGpu = m_transform.isIdentity() && m_reader && m_reader->usesHardwareDecode();
    }
    std::optional<DecodedVideoFrame> decodeAt(double fileTime, double tolerance) {
        if (!m_reader)
            return std::nullopt;
        const double end = std::max(m_reader->duration() - 1e-4, 0.0);
        const double clamped = std::min(std::max(fileTime, 0.0), end);
        // Scrubbing seeks (tolerance >= 0.4s) or 4K/8K playback jumps (tolerance >= 0.2s)
        // land directly on the nearest keyframe in O(1) decode like PotPlayer Fast Seek.
        if (tolerance >= 0.4 || (tolerance >= 0.2 && m_reader->size().width() >= 3840))
            return m_reader->seekKeyframeAt(clamped);
        return m_reader->frameAt(clamped, tolerance);
    }
    void push(const DecodedVideoFrame &frame, double outputTime) {
        PlaybackVideoFrame picture;
        picture.outputTime = outputTime;
        if (frame.gpuFrame && frame.gpuFrame->isValid() && m_transform.isIdentity()) {
            picture.gpuFrame = frame.gpuFrame;
        } else {
            picture.image = oriented(frame.image, m_transform);
        }
        std::lock_guard lock(m_mutex);
        if (!m_seek)
            m_frames.push_back(std::move(picture));
    }
    void land(Command command) {
        bool finished = false;
        std::optional<PlaybackVideoFrame> picture;
        double landedOutputTime = command.time;
        try {
            m_exhausted = false;
            m_segment = segmentIndex(command.time);
            if (m_segment >= 0)
                switchReaderForSegment(m_segment);
            if (const auto fileTime = m_track.sourceTime(command.time); fileTime && m_reader)
                if (const auto frame = decodeAt(*fileTime, command.tolerance)) {
                    const auto &segments = m_track.segments();
                    if (command.tolerance >= 0.2 && m_reader->size().width() >= 3840 &&
                        m_segment >= 0 && m_segment < segments.size() &&
                        segments[m_segment].sourceTimeScale > 1e-6) {
                        const auto &seg = segments[m_segment];
                        const double actualFile = frame->presentationTime100ns / 1e7;
                        landedOutputTime =
                            seg.outputStart +
                            std::max(actualFile - seg.sourceStart, 0.0) / seg.sourceTimeScale;
                    }
                    PlaybackVideoFrame landedPic;
                    landedPic.outputTime = landedOutputTime;
                    if (frame->gpuFrame && frame->gpuFrame->isValid() && m_transform.isIdentity()) {
                        landedPic.gpuFrame = frame->gpuFrame;
                    } else {
                        landedPic.image = oriented(frame->image, m_transform);
                    }
                    picture = std::move(landedPic);
                }
            m_lastLandedTime.store(landedOutputTime, std::memory_order_relaxed);
            finished = m_reader != nullptr;
        } catch (const std::exception &error) {
            m_failed(QString::fromUtf8(error.what()));
        }
        {
            std::lock_guard lock(m_mutex);
            // A seek replaced while decoding completes unfinished.
            if (m_seek)
                finished = false;
            else {
                m_frames.clear();
                if (picture)
                    m_frames.push_back(std::move(*picture));
            }
        }
        if (command.landed)
            command.landed(finished);
    }
    void decodeNext() {
        try {
            const auto &segments = m_track.segments();
            if (m_segment < 0 || m_segment >= segments.size()) {
                m_segment = segmentIndex(m_clock());
                if (m_segment < 0) {
                    m_exhausted = true;
                    return;
                }
            }
            switchReaderForSegment(m_segment);
            const auto &segment = segments[m_segment];
            // Freeze-frame segment: emit the exact frozen source frame once and hold until the next segment.
            if (segment.isFreezeFrame || segment.sourceTimeScale <= 1e-6) {
                if (const auto frame = decodeAt(segment.sourceStart, 0))
                    push(*frame, segment.outputStart);
                if (++m_segment >= segments.size())
                    m_exhausted = true;
                return;
            }
            // For high-FPS recordings (90/120/165 fps) played in 60 Hz preview or
            // temporary decode lag, skip intermediate frames without GPU->BGRA conversion.
            double lastQueuedOut = -1e9;
            {
                std::scoped_lock lock(m_mutex);
                if (!m_frames.empty())
                    lastQueuedOut = m_frames.back().outputTime;
            }
            int behindSkipped = 0;
            for (int skipped = 0; skipped < 24; ++skipped) {
                const auto peekPts = m_reader->peekNextPresentationTime100ns();
                if (!peekPts)
                    break;
                const double peekFileTime = *peekPts / 1e7;
                if (peekFileTime >= segment.sourceStart + segment.sourceDuration - 1e-6)
                    break;
                const double peekOutputTime =
                    segment.outputStart +
                    (peekFileTime - segment.sourceStart) / segment.sourceTimeScale;
                const double now = m_clock();
                const bool decimateHighFps =
                    (lastQueuedOut > -1e8 && peekOutputTime > lastQueuedOut &&
                     peekOutputTime - lastQueuedOut < (1.0 / 75.0));
                const bool behindClock =
                    (behindSkipped < 4 && peekOutputTime < now - 0.03 && peekOutputTime >= now - 0.5);
                if (!decimateHighFps && !behindClock)
                    break;
                if (behindClock && !decimateHighFps)
                    ++behindSkipped;
                if (!m_reader->skipNextFrame())
                    break;
            }
            const auto next = m_reader->nextFrame();
            if (!next) {
                if (++m_segment >= segments.size()) {
                    m_exhausted = true;
                    return;
                }
                switchReaderForSegment(m_segment);
                const auto &following = segments[m_segment];
                if (const auto frame = decodeAt(following.sourceStart, 0))
                    push(*frame, following.outputStart);
                return;
            }
            const double fileTime = next->presentationTime100ns / 1e7;
            if (fileTime >= segment.sourceStart + segment.sourceDuration - 1e-6) {
                // The insert ended; continue with the next one.
                if (++m_segment >= segments.size()) {
                    m_exhausted = true;
                    return;
                }
                const QString prevPath = m_activePath;
                switchReaderForSegment(m_segment);
                const auto &following = segments[m_segment];
                if (following.isFreezeFrame || following.sourceTimeScale <= 1e-6) {
                    if (const auto frame = decodeAt(following.sourceStart, 0))
                        push(*frame, following.outputStart);
                    if (++m_segment >= segments.size())
                        m_exhausted = true;
                    return;
                }
                // Same-source contiguous split: reuse the already-decoded frame directly
                // instead of triggering a backward MF keyframe seek at the cut seam.
                if (m_activePath == prevPath && fileTime >= following.sourceStart - 1e-4 &&
                    fileTime < following.sourceStart + following.sourceDuration - 1e-6) {
                    const double mappedOut =
                        following.outputStart +
                        std::max(fileTime - following.sourceStart, 0.0) / following.sourceTimeScale;
                    push(*next, mappedOut);
                    return;
                }
                if (const auto frame = decodeAt(following.sourceStart, 0))
                    push(*frame, following.outputStart);
                return;
            }
            const double outputTime =
                segment.outputStart + (fileTime - segment.sourceStart) / segment.sourceTimeScale;
            const double now = m_clock();
            if (outputTime < now - 0.6) {
                // Far behind the clock (severe decode stall): jump ahead via O(1) keyframe seek
                // on 4K/8K so we never trigger a 100-frame exact-GOP scan spiral.
                const double target = now + 0.35;
                m_segment = segmentIndex(target);
                if (m_segment >= 0)
                    switchReaderForSegment(m_segment);
                if (const auto file = m_track.sourceTime(target))
                    if (const auto frame = decodeAt(*file, 0.25))
                        push(*frame, target);
                return;
            }
            push(*next, outputTime);
        } catch (const std::exception &error) {
            m_exhausted = true;
            m_failed(QString::fromUtf8(error.what()));
        }
    }
    void run() {
        keepMultithreadedApartment();
        try {
            switchReaderForSegment(0);
        } catch (const std::exception &error) {
            m_failed(QString::fromUtf8(error.what()));
        }
        std::unique_lock lock(m_mutex);
        while (true) {
            const auto wakeReady = [this] {
                return m_stop || m_seek || !m_superseded.empty() || (m_reader && needsMore());
            };
            if (m_playing) {
                m_changed.wait_for(lock, std::chrono::milliseconds(4), wakeReady);
            } else {
                m_changed.wait(lock, wakeReady);
            }
            if (m_stop)
                break;
            if (!m_superseded.empty()) {
                auto superseded = std::move(m_superseded);
                m_superseded.clear();
                lock.unlock();
                for (auto &landed : superseded)
                    landed(false);
                lock.lock();
                continue;
            }
            if (m_seek) {
                auto command = std::move(*m_seek);
                m_seek.reset();
                lock.unlock();
                land(std::move(command));
                lock.lock();
                continue;
            }
            if (m_playing)
                prune(m_clock());
            if (m_reader && needsMore()) {
                lock.unlock();
                decodeNext();
                lock.lock();
            }
        }
        lock.unlock();
        for (auto &landed : m_superseded)
            landed(false);
        if (m_seek && m_seek->landed)
            m_seek->landed(false);
    }

    QString m_path;
    TimelineCompositionTrack m_track;
    std::function<double()> m_clock;
    std::function<void(QString)> m_failed;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::optional<Command> m_seek;
    std::vector<Landed> m_superseded;
    bool m_playing = false, m_stop = false;
    bool m_useSharedGpu = false;
    std::atomic<double> m_lastLandedTime{0.0};
    std::deque<PlaybackVideoFrame> m_frames;
    // Worker thread only.
    QHash<QString, std::shared_ptr<ReaderEntry>> m_readers;
    QString m_activePath;
    VideoReader *m_reader = nullptr;
    QTransform m_transform;
    int m_segment = -1;
    bool m_exhausted = false;
    std::thread m_thread;
};

class StreamOutput final : public WindowsPlaybackVideoOutput {
  public:
    explicit StreamOutput(std::shared_ptr<VideoStream> stream) : m_stream(std::move(stream)) {}
    std::optional<PlaybackVideoFrame> frame(double itemTime) override {
        return m_stream->frame(itemTime);
    }
    // The landed seek normally left the picture; otherwise wait briefly.
    void requestInitialFrame(double itemTime,
                             std::function<void(std::optional<QImage>)> completion) override {
        poll(m_stream, itemTime, std::move(completion), 0);
    }

  private:
    static void poll(std::shared_ptr<VideoStream> stream, double itemTime,
                     std::function<void(std::optional<QImage>)> completion, int attempt) {
        if (const auto picture = stream->frame(itemTime)) {
            if (!picture->image.isNull())
                completion(picture->image);
            else
                completion(std::nullopt);
            return;
        }
        if (attempt >= 26) {
            completion(std::nullopt);
            return;
        }
        QTimer::singleShot(20, qApp, [stream, itemTime, completion, attempt] {
            poll(stream, itemTime, completion, attempt + 1);
        });
    }
    std::shared_ptr<VideoStream> m_stream;
};

// MARK: - Transport

// Shared by the transport and its decoder thread, which can outlive the
// transport while the renderer still holds the video output.
struct TransportClock {
    mutable std::mutex mutex;
    double duration = 0;
    bool playing = false, audioMaster = false;
    double anchorItem = 0, anchorHost = 0;
    float rate = 1;
    std::shared_ptr<WasapiAudioOutput> audio;
    double now() const {
        std::lock_guard lock(mutex);
        if (!playing)
            return anchorItem;
        const double elapsed = audioMaster && audio
                                   ? audio->playedSeconds()
                                   : std::max(editorPlaybackUptime() - anchorHost, 0.0) * rate;
        return std::min(anchorItem + elapsed, duration);
    }
};

class WindowsPlaybackTransport final : public QObject, public EditorPlaybackTransport {
  public:
    WindowsPlaybackTransport(const EditorPreparedMedia &media, EditorPlaybackRole role)
        : m_duration(media.outputDuration()), m_clock(std::make_shared<TransportClock>()) {
        m_clock->duration = m_duration;
        const auto &composition = *media.payload->composition;
        const bool camera = role == EditorPlaybackRole::camera;
        const auto &track = camera ? *composition.camera : composition.primaryVideo;
        const auto &input = camera ? media.request.camera : media.request.source;
        QPointer<WindowsPlaybackTransport> self(this);
        m_stream = std::make_shared<VideoStream>(
            input->path, track, [clock = m_clock] { return clock->now(); },
            [self](QString message) {
                QMetaObject::invokeMethod(
                    self, [self, message] {
                        if (self && self->m_failed)
                            self->m_failed(message);
                    },
                    Qt::QueuedConnection);
            });
        output = std::make_shared<StreamOutput>(m_stream);
        if (!camera && (composition.systemAudio || composition.microphone))
            prepareAudio(media);
        m_endTimer.setInterval(30);
        QObject::connect(&m_endTimer, &QTimer::timeout, this, [this] { checkEnd(); });
    }
    ~WindowsPlaybackTransport() override {
        m_endTimer.stop();
        if (m_audio)
            m_audio->stop();
    }
    std::shared_ptr<StreamOutput> output;

    double currentTime() const override {
        return now();
    }
    float rate() const override {
        std::lock_guard lock(m_clock->mutex);
        return m_clock->playing ? m_clock->rate : 0;
    }
    bool clockIsAdvancing() const override {
        std::lock_guard lock(m_clock->mutex);
        return m_clock->playing && editorPlaybackUptime() >= m_clock->anchorHost;
    }
    void play() override {
        play(now(), editorPlaybackUptime(), 1);
    }
    void playImmediately(float rate) override {
        play(now(), editorPlaybackUptime(), rate);
    }
    void play(double itemTime, double hostTime, float rate) override {
        if (rate <= 0) {
            pause();
            return;
        }
        stopAudio();
        const double start = EditorPlaybackClockPolicy::clampedTime(itemTime, m_duration);
        {
            std::lock_guard lock(m_clock->mutex);
            m_clock->playing = true;
            m_clock->anchorItem = start;
            m_clock->anchorHost = hostTime;
            m_clock->rate = rate;
            m_clock->audioMaster = false;
        }
        startAudio(start, hostTime, rate);
        m_stream->setPlaying(true);
        m_endTimer.start();
    }
    void pause() override {
        const double time = now();
        {
            std::lock_guard lock(m_clock->mutex);
            m_clock->playing = false;
            m_clock->anchorItem = time;
            m_clock->audioMaster = false;
        }
        m_resumeAfterSeek = false;
        stopAudio();
        m_stream->setPlaying(false);
        m_endTimer.stop();
    }
    void cancelPendingSeeks() override {
        ++m_seekID;
        if (auto completion = std::exchange(m_pendingCompletion, {}))
            postCompletion(std::move(completion), false);
    }
    void seek(double time, double toleranceBefore, double toleranceAfter,
              std::function<void(bool)> completion) override {
        if (auto previous = std::exchange(m_pendingCompletion, {}))
            postCompletion(std::move(previous), false);
        const quint64 id = ++m_seekID;
        m_pendingCompletion = std::move(completion);
        const double target = EditorPlaybackClockPolicy::clampedTime(time, m_duration);
        bool wasPlaying;
        {
            std::lock_guard lock(m_clock->mutex);
            wasPlaying = m_clock->playing;
            // The clock holds at the target until the picture has landed.
            m_clock->playing = false;
            m_clock->anchorItem = target;
            m_clock->audioMaster = false;
        }
        if (wasPlaying) {
            stopAudio();
            m_resumeAfterSeek = true;
        }
        QPointer<WindowsPlaybackTransport> self(this);
        m_stream->seek(target, std::max(toleranceBefore, toleranceAfter), [self, id, target](bool finished) {
            QMetaObject::invokeMethod(
                self, [self, id, target, finished] {
                    if (!self || self->m_seekID != id)
                        return;
                    const double landed =
                        finished ? EditorPlaybackClockPolicy::clampedTime(
                                       self->m_stream->lastLandedTime(), self->m_duration)
                                 : target;
                    {
                        std::lock_guard lock(self->m_clock->mutex);
                        self->m_clock->anchorItem = landed;
                    }
                    auto completion = std::exchange(self->m_pendingCompletion, {});
                    if (std::exchange(self->m_resumeAfterSeek, false))
                        self->play(landed, editorPlaybackUptime(), self->m_clock->rate);
                    if (completion)
                        completion(finished);
                },
                Qt::QueuedConnection);
        });
    }
    void setAudio(const AudioStyle &audio,
                  const QMap<QString, PrimarySegmentAudioOverrides> &overrides) override {
        if (m_mixer && m_composition)
            m_mixer->setMix(timelineAudioMix(*m_composition, *m_timeline, audio, overrides));
    }
    void setAudioClips(const QVector<AudioClip> &clips, const QString &packagePath,
                       float micCalibrationGain) override {
        if (clips.isEmpty() && !m_mixer)
            return;
        if (!m_mixer) {
            try {
                if (!m_audio) {
                    m_audio = std::make_shared<WasapiAudioOutput>();
                    m_clock->audio = m_audio;
                }
                m_mixer = std::make_shared<TimelineAudioMixRenderer>(m_audio->sampleRate(), 2);
                m_mixer->setMicrophoneCalibrationGain(micCalibrationGain);
            } catch (const std::exception &) {
                return;
            }
        }
        const int rate = m_mixer->sampleRate();
        std::vector<TimelineAudioClipTrack> opened;
        QVector<std::pair<double, double>> clipVoiceRanges;
        for (const auto &clip : clips) {
            if (clip.isMuted || clip.volume <= 1e-6 || clip.timing.duration <= 0)
                continue;
            const QString resolved =
                ProjectMediaExchange::resolvePackageMediaPath(packagePath, clip.sourcePath);
            try {
                float gain = 1.0f;
                if (clip.videoOrigin && clip.videoOrigin->normalizesAsVoice) {
                    const auto analysis = MicrophoneLoudnessCache::shared().analysis(resolved);
                    gain = analysis.calibrationGain;
                    const double scale = std::max(clip.playbackRate, 0.1);
                    const double srcEnd = clip.sourceStart + clip.timing.duration * scale;
                    for (const auto &r : analysis.speechRanges) {
                        const double lo = std::max(r.first, clip.sourceStart);
                        const double hi = std::min(r.second, srcEnd);
                        if (hi > lo) {
                            clipVoiceRanges.push_back(
                                {clip.timing.startTime + (lo - clip.sourceStart) / scale,
                                 clip.timing.startTime + (hi - clip.sourceStart) / scale});
                        }
                    }
                }
                opened.push_back(
                    {clip, std::make_unique<MediaFoundationAudioSource>(resolved, rate, 2), gain});
            } catch (const std::exception &) {
            }
        }
        m_detachedVoiceSpeechRanges = std::move(clipVoiceRanges);
        m_mixer->setAudioClips(std::move(opened));
        refreshCombinedSpeechRanges();
    }
    void setSpeechRanges(const QVector<std::pair<double, double>> &ranges) override {
        m_subtitleSpeechRanges = ranges;
        refreshCombinedSpeechRanges();
    }
    void setInteractionSound(const InteractionSoundMix &mix,
                             const QVector<InteractionSoundEvent> &events) override {
        if (m_mixer)
            m_mixer->setInteractionSound(mix, events);
    }
    void setEventHandlers(std::function<void()> didPlayToEnd,
                          std::function<void(QString)> failed) override {
        m_didPlayToEnd = std::move(didPlayToEnd);
        m_failed = std::move(failed);
    }

  private:
    double now() const {
        return m_clock->now();
    }
    void prepareAudio(const EditorPreparedMedia &media) {
        try {
            m_audio = std::make_shared<WasapiAudioOutput>();
            m_clock->audio = m_audio;
        } catch (const std::exception &) {
            // No usable output device: the transport runs on the host clock.
            return;
        }
        const int rate = m_audio->sampleRate();
        m_composition = *media.payload->composition;
        m_timeline = media.plan().timeline;
        const auto overrideFactory = [rate](const QString &overridePath) -> std::unique_ptr<AudioSampleSource> {
            return std::make_unique<MediaFoundationAudioSource>(overridePath, rate, 2);
        };
        const auto track = [&](const std::optional<TimelineCompositionTrack> &composition,
                               const std::optional<EditorMediaInput> &input)
            -> std::unique_ptr<TimelineAudioTrackRenderer> {
            if (!composition || !input)
                return nullptr;
            try {
                return std::make_unique<TimelineAudioTrackRenderer>(
                    *composition, std::make_unique<MediaFoundationAudioSource>(input->path, rate, 2),
                    rate, 2, overrideFactory);
            } catch (const std::exception &) {
                return nullptr;
            }
        };
        m_mixer = std::make_shared<TimelineAudioMixRenderer>(rate, 2);
        m_mixer->setTracks(track(m_composition->systemAudio, media.request.source),
                           track(m_composition->microphone, media.request.microphone));
        m_mixer->setMicrophoneCalibrationGain(media.payload->microphoneCalibrationGain);
        if (m_composition->microphone && media.request.microphone) {
            const auto srcSpeech =
                MicrophoneLoudnessCache::shared().speechRanges(media.request.microphone->path);
            m_vadSpeechRanges = TimelineAudioMixRenderer::mapSourceRangesToTrack(
                srcSpeech, *m_composition->microphone);
            refreshCombinedSpeechRanges();
        }
    }
    void refreshCombinedSpeechRanges() {
        if (!m_mixer)
            return;
        QVector<std::pair<double, double>> combined;
        combined.reserve(m_vadSpeechRanges.size() + m_detachedVoiceSpeechRanges.size() +
                         m_subtitleSpeechRanges.size());
        combined.append(m_vadSpeechRanges);
        combined.append(m_detachedVoiceSpeechRanges);
        combined.append(m_subtitleSpeechRanges);
        m_mixer->setSpeechRanges(std::move(combined));
    }
    void startAudio(double itemTime, double hostTime, float rate) {
        if (!m_audio || !m_mixer || !m_mixer->hasTracks() || std::abs(rate - 1) > 1e-6)
            return;
        m_mixer->seek(itemTime);
        const auto mixer = m_mixer;
        try {
            m_audio->start([mixer](float *out, int frames) { mixer->render(out, frames); }, hostTime);
            std::lock_guard lock(m_clock->mutex);
            m_clock->audioMaster = true;
        } catch (const std::exception &) {
        }
    }
    void stopAudio() {
        if (m_audio)
            m_audio->stop();
    }
    void checkEnd() {
        if (now() < m_duration - 0.0005)
            return;
        pause();
        {
            std::lock_guard lock(m_clock->mutex);
            m_clock->anchorItem = m_duration;
        }
        if (m_didPlayToEnd)
            m_didPlayToEnd();
    }
    void postCompletion(std::function<void(bool)> completion, bool finished) {
        QMetaObject::invokeMethod(
            this, [completion = std::move(completion), finished] { completion(finished); },
            Qt::QueuedConnection);
    }

    double m_duration;
    std::shared_ptr<TransportClock> m_clock;
    bool m_resumeAfterSeek = false;
    quint64 m_seekID = 0;
    std::function<void(bool)> m_pendingCompletion;
    std::function<void()> m_didPlayToEnd;
    std::function<void(QString)> m_failed;
    std::shared_ptr<WasapiAudioOutput> m_audio;
    std::shared_ptr<TimelineAudioMixRenderer> m_mixer;
    QVector<std::pair<double, double>> m_vadSpeechRanges;
    QVector<std::pair<double, double>> m_detachedVoiceSpeechRanges;
    QVector<std::pair<double, double>> m_subtitleSpeechRanges;
    std::optional<TimelineCompositionBundle> m_composition;
    std::optional<TimelineMap> m_timeline;
    std::shared_ptr<VideoStream> m_stream;
    QTimer m_endTimer;
};

// Idle readers for paused pictures, reused per file like the thumbnail pool.
struct PausedReader {
    QString path;
    QTransform transform;
    std::unique_ptr<VideoReader> reader;
};
std::mutex pausedReaderMutex;
std::vector<PausedReader> pausedReaders;
} // namespace

EditorPlaybackController::TransportFactory windowsPlaybackTransportFactory() {
    return [](const EditorPreparedMedia &media, EditorPlaybackRole role,
              bool) -> std::optional<EditorPlaybackItem> {
        const auto &composition = media.payload->composition;
        const bool camera = role == EditorPlaybackRole::camera;
        if (!composition || (camera && (!composition->camera || !media.request.camera)) ||
            (!camera && !media.request.source))
            return std::nullopt;
        auto transport = std::make_shared<WindowsPlaybackTransport>(media, role);
        auto output = transport->output;
        return EditorPlaybackItem{std::move(transport), std::move(output)};
    };
}

EditorPlaybackController::PausedFrameDecoder windowsPausedFrameDecoder() {
    return [](const EditorPreparedMedia &media, EditorPlaybackRole role, double outputTime,
              const std::function<bool()> &cancelled) -> std::optional<QImage> {
        const auto &composition = media.payload->composition;
        const bool camera = role == EditorPlaybackRole::camera;
        const auto &input = camera ? media.request.camera : media.request.source;
        if (!composition || !input || (camera && !composition->camera))
            return std::nullopt;
        const auto &track = camera ? *composition->camera : composition->primaryVideo;
        const auto seg = track.segmentAt(outputTime);
        const QString targetPath =
            (seg && !seg->sourcePathOverride.isEmpty()) ? seg->sourcePathOverride : input->path;
        const auto fileTime = track.sourceTime(outputTime);
        if (!fileTime)
            return std::nullopt;
        keepMultithreadedApartment();
        PausedReader lease;
        {
            std::lock_guard lock(pausedReaderMutex);
            const auto found = std::find_if(pausedReaders.begin(), pausedReaders.end(),
                                            [&](const auto &idle) { return idle.path == targetPath; });
            if (found != pausedReaders.end()) {
                lease = std::move(*found);
                pausedReaders.erase(found);
            }
        }
        if (!lease.reader) {
            lease.path = targetPath;
            lease.transform = preferredTransform(targetPath);
            lease.reader = std::make_unique<VideoReader>(targetPath);
            lease.reader->setMaxOutputSize(displayPreviewMaxSize());
        }
        lease.reader->setInterruption(cancelled);
        const double end = std::max(lease.reader->duration() - 1e-4, 0.0);
        const auto frame = lease.reader->frameAt(std::min(std::max(*fileTime, 0.0), end));
        lease.reader->setInterruption({});
        std::optional<QImage> image;
        if (frame)
            image = oriented(frame->image, lease.transform);
        std::lock_guard lock(pausedReaderMutex);
        pausedReaders.push_back(std::move(lease));
        if (pausedReaders.size() > 2)
            pausedReaders.erase(pausedReaders.begin());
        return image;
    };
}
} // namespace dogsc
