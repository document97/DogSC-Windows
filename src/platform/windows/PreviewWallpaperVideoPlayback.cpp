#include "PreviewWallpaperVideoPlayback.h"
#include "VideoReader.h"
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QPointer>
#include <QTextStream>
#include <cmath>
#include <objbase.h>
#include <windows.h>
namespace dogsc {
namespace {
struct DisplayCapabilities {
    QSize maxPreviewSize{1920, 1080};
    double maxRefreshHz = 60.0;
};

DisplayCapabilities queryDisplayCapabilities() {
    struct Probe {
        DWORD maxPhysEdge = 0;
        DWORD maxRefreshHz = 0;
    } probe;
    auto checkMonitor = [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
        auto *out = reinterpret_cast<Probe *>(lParam);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) {
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) {
                const DWORD edge = (std::max)(dm.dmPelsWidth, dm.dmPelsHeight);
                if (edge > out->maxPhysEdge)
                    out->maxPhysEdge = edge;
                if (dm.dmDisplayFrequency > out->maxRefreshHz && dm.dmDisplayFrequency <= 480)
                    out->maxRefreshHz = dm.dmDisplayFrequency;
            }
        }
        return TRUE;
    };
    EnumDisplayMonitors(nullptr, nullptr, checkMonitor, reinterpret_cast<LPARAM>(&probe));
    DisplayCapabilities caps;
    caps.maxPreviewSize = (probe.maxPhysEdge >= 3840) ? QSize(3840, 2160) : QSize(1920, 1080);
    caps.maxRefreshHz = (probe.maxRefreshHz >= 60)
                            ? static_cast<double>(std::clamp<DWORD>(probe.maxRefreshHz, 60, 240))
                            : 60.0;
    return caps;
}
// Match PlaybackEngine::VideoStream's queue architecture:
// 4 frames in hardware shared-GPU mode (safe inside VideoReader's 8-slot DXGI ring),
// 8 frames in software fallback mode.
constexpr size_t sharedQueueLimit = 4;
constexpr size_t softwareQueueLimit = 8;

// Signed phase difference (frameTime - target) wrapped onto [-duration/2, +duration/2).
double signedLoopDelta(double frameTime, double target, double duration) {
    if (!(duration > 0) || !std::isfinite(frameTime) || !std::isfinite(target))
        return frameTime - target;
    double d = std::fmod(frameTime - target, duration);
    const double half = duration * 0.5;
    if (d >= half)
        d -= duration;
    else if (d < -half)
        d += duration;
    return d;
}

// Forward circular lag from `fromTime` to `toTime` in [0, duration).
double circularForwardLag(double fromTime, double toTime, double duration) {
    if (!(duration > 0) || !std::isfinite(fromTime) || !std::isfinite(toTime))
        return 0.0;
    double lag = std::fmod(toTime - fromTime, duration);
    if (lag < 0.0)
        lag += duration;
    return lag;
}

void writeWallpaperDiag(const QString &line) {
    QFile f(QDir::tempPath() + QStringLiteral("/dogsc_wallpaper_diag.txt"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << line << '\n';
    }
}

struct ComScope {
    bool owned = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ~ComScope() {
        if (owned)
            CoUninitialize();
    }
};
} // namespace

PreviewWallpaperVideoPlayback::PreviewWallpaperVideoPlayback(QObject *parent) : QObject(parent) {}

PreviewWallpaperVideoPlayback::~PreviewWallpaperVideoPlayback() {
    invalidate();
}

double PreviewWallpaperVideoPlayback::localTime(double outputTime, double duration) {
    if (!(duration > 0) || !std::isfinite(outputTime))
        return 0;
    const double remainder = std::fmod(outputTime, duration);
    return remainder >= 0 ? remainder : remainder + duration;
}

double PreviewWallpaperVideoPlayback::duration() const {
    std::lock_guard lock(m_mutex);
    return m_duration;
}

void PreviewWallpaperVideoPlayback::configure(const QString &path) {
    if (path == m_path)
        return;
    const auto latest = m_latestTick;
    invalidate();
    m_path = path;
    m_latestTick = latest;
    if (path.isEmpty())
        return;
    {
        std::lock_guard lock(m_mutex);
        m_stop = false;
        // Prime at the editor's latest output time: exact while paused.
        m_request = {1, latest ? latest->outputTime : 0, latest && latest->isPlaying};
    }
    m_worker = std::thread([this, path] { run(path); });
}

void PreviewWallpaperVideoPlayback::setMaxOutputSize(QSize maxSize) {
    std::lock_guard lock(m_mutex);
    if (maxSize.isValid() && maxSize.width() > 0 && maxSize.height() > 0)
        m_maxOutputSize = maxSize;
}

void PreviewWallpaperVideoPlayback::invalidate() {
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_worker.joinable())
        m_worker.join();
    std::lock_guard lock(m_mutex);
    m_frames.clear();
    m_duration = 0;
    m_isPrimed = false;
    m_request = {};
    m_completedSerial = 0;
    m_clockTarget = 0;
    m_phaseOffset = 0;
    m_usesHardwareDecode = false;
    m_path.clear();
    m_lastDiscontinuityID.reset();
    m_latestTick.reset();
    m_lastCopiedTime.reset();
    m_lastRequestedTarget.reset();
    m_lastPlaybackSeekSteady = {};
    m_running = false;
}

void PreviewWallpaperVideoPlayback::synchronize(const std::optional<EditorPlaybackRenderTick> &tick) {
    m_latestTick = tick;
    if (!tick) {
        m_running = false;
        std::lock_guard lock(m_mutex);
        m_request.playing = false;
        return;
    }
    bool primed;
    {
        std::lock_guard lock(m_mutex);
        primed = m_isPrimed && m_duration > 0;
    }
    if (primed)
        applySynchronization(*tick, false);
}

void PreviewWallpaperVideoPlayback::applySynchronization(const EditorPlaybackRenderTick &tick,
                                                         bool force) {
    const double dur = duration();
    const double target = localTime(tick.outputTime, dur);
    double phaseOffset = 0;
    bool seekInFlight = false;
    bool hasBuffered = false;
    double bufferedTime = 0;
    {
        std::lock_guard lock(m_mutex);
        m_clockTarget = target;
        phaseOffset = m_phaseOffset;
        seekInFlight = (m_request.serial != m_completedSerial);
        hasBuffered = !m_frames.empty();
        if (hasBuffered)
            bufferedTime = m_frames.front().time;
    }
    const auto current = m_lastCopiedTime;
    const bool discontinuity = m_lastDiscontinuityID != tick.discontinuityID;
    m_lastDiscontinuityID = tick.discontinuityID;
    if (!tick.isPlaying) {
        const bool wasRunning = m_running;
        m_running = false;
        if (wasRunning && !force) {
            // Do not flush/re-seek the looping background on a pause or transient mid-seek
            // pause; simply hold the current picture so playback resume is 0ms instant.
            {
                std::lock_guard lock(m_mutex);
                m_request.playing = false;
            }
            m_lastRequestedTarget = target;
            return;
        }
        // Stationary scrub/jump while already paused: single O(1) keyframe seek.
        const double previous = m_lastRequestedTarget.value_or(current.value_or(NAN));
        if (force || !std::isfinite(previous) || std::abs(previous - target) > 0.15)
            requestSeek(target, false);
        return;
    }
    if (force || discontinuity || !m_running) {
        // Decouple looping background from main-window seeks: if the decoder is already warm,
        // re-lock phase in place instead of flushing DXVA and contending with the foreground seek.
        if (!force && (current.has_value() || hasBuffered)) {
            const double anchor = current.value_or(bufferedTime);
            m_running = true;
            m_lastRequestedTarget.reset();
            {
                std::lock_guard lock(m_mutex);
                m_clockTarget = target;
                if (dur > 0)
                    m_phaseOffset = signedLoopDelta(anchor, target, dur);
                m_request.playing = true;
            }
            m_wake.notify_all();
            return;
        }
        if (!seekInFlight || force)
            requestSeek(target, true);
        return;
    }
    if (seekInFlight || !current)
        return;
    const double effectiveTarget = localTime(target + phaseOffset, dur);
    const double diff = std::abs(signedLoopDelta(*current, effectiveTarget, dur));
    if (diff > 2.5 && dur > 0) {
        std::lock_guard lock(m_mutex);
        m_phaseOffset = signedLoopDelta(*current, target, dur);
    }
}

void PreviewWallpaperVideoPlayback::requestSeek(double target, bool playing) {
    m_running = playing;
    m_lastRequestedTarget = playing ? std::nullopt : std::optional(target);
    m_lastCopiedTime.reset();
    if (playing)
        m_lastPlaybackSeekSteady = std::chrono::steady_clock::now();
    {
        std::lock_guard lock(m_mutex);
        // Drop stale frames from the pre-seek loop position immediately so rendering holds
        // its last presented frame until the seek lands instead of popping wrong-loop frames.
        m_frames.clear();
        m_clockTarget = std::max(target, 0.0);
        if (!playing)
            m_phaseOffset = 0.0;
        m_request = {m_request.serial + 1, std::max(target, 0.0), playing};
    }
    m_wake.notify_all();
}

std::optional<WallpaperVideoFrame> PreviewWallpaperVideoPlayback::copyWallpaperFrame(double outputTime) {
    std::unique_lock lock(m_mutex);
    if (!(m_duration > 0) || m_frames.empty())
        return std::nullopt;
    const double rawTarget = localTime(outputTime, m_duration);
    m_clockTarget = rawTarget;
    bool dropped = false;
    Frame chosen;
    if (!m_request.playing) {
        // A paused seek leaves the newest keyframe or exact picture at the back.
        chosen = m_frames.back();
    } else {
        // Match PlaybackEngine::VideoStream::frame(): advance past frames whose successor
        // is already due on the circular timeline, and always vend m_frames.front().
        const double effectiveTarget = localTime(rawTarget + m_phaseOffset, m_duration);
        while (m_frames.size() >= 2 &&
               signedLoopDelta(m_frames[1].time, effectiveTarget, m_duration) <= 0.0005) {
            m_frames.pop_front();
            dropped = true;
        }
        chosen = m_frames.front();
    }
    lock.unlock();
    if (dropped)
        m_wake.notify_all();
    if (m_lastCopiedTime && *m_lastCopiedTime == chosen.time)
        return std::nullopt;
    m_lastCopiedTime = chosen.time;
    return WallpaperVideoFrame{std::move(chosen.image), std::move(chosen.gpuFrame)};
}

std::optional<QImage> PreviewWallpaperVideoPlayback::copyFrame(double outputTime) {
    auto frame = copyWallpaperFrame(outputTime);
    if (!frame || frame->image.isNull())
        return std::nullopt;
    return std::move(frame->image);
}

void PreviewWallpaperVideoPlayback::run(QString path) {
    ComScope com;
    QPointer<PreviewWallpaperVideoPlayback> self(this);
    std::unique_ptr<VideoReader> reader;
    bool hwDecode = false;
    const DisplayCapabilities displayCaps = queryDisplayCapabilities();
    const double minFrameSpacing = 1.0 / (displayCaps.maxRefreshHz + 2.0);
    try {
        reader = std::make_unique<VideoReader>(path);
        QSize maxSize;
        {
            std::lock_guard lock(m_mutex);
            maxSize = m_maxOutputSize.isValid() ? m_maxOutputSize : displayCaps.maxPreviewSize;
        }
        reader->setMaxOutputSize(maxSize);
        reader->setSharedGpuOutputEnabled(true);
        reader->setInterruption([this] {
            std::lock_guard lock(m_mutex);
            return m_stop;
        });
        hwDecode = reader->usesHardwareDecode();
        const double duration = reader->duration();
        const double fps = 30; // refined from the first two decoded pictures
        writeWallpaperDiag(QStringLiteral("[open] path=%1 hw=%2 size=%3x%4 dur=%5s")
                               .arg(path)
                               .arg(hwDecode ? 1 : 0)
                               .arg(reader->size().width())
                               .arg(reader->size().height())
                               .arg(duration, 0, 'f', 2));
        std::lock_guard lock(m_mutex);
        m_duration = std::max(duration, 0.0);
        m_frameInterval = 1 / fps;
        m_usesHardwareDecode = hwDecode;
    } catch (...) {
        // The inspector keeps the chosen file and export reports a precise
        // error; preview stays on the previously presented picture.
        return;
    }
    const size_t queueCap = hwDecode ? sharedQueueLimit : softwareQueueLimit;
    quint64 handledSerial = 0;
    std::optional<double> previousTime;
    const auto publish = [&](const DecodedVideoFrame &frame, bool reset) {
        const double time = frame.presentationTime100ns / 1e7;
        std::lock_guard lock(m_mutex);
        if (reset)
            m_frames.clear();
        if (previousTime && time > *previousTime)
            m_frameInterval = std::clamp(time - *previousTime, 1.0 / 240, 1.0 / 10);
        previousTime = time;
        m_frames.push_back({frame.image, frame.gpuFrame, time});
    };
    const auto notifyFrameReady = [&](bool firstPrime) {
        QMetaObject::invokeMethod(
            this,
            [self, firstPrime] {
                if (!self)
                    return;
                // Join the editor's latest output time once primed.
                if (firstPrime && self->m_latestTick) {
                    if (self->m_latestTick->isPlaying)
                        self->applySynchronization(*self->m_latestTick, true);
                    else
                        self->m_lastDiscontinuityID = self->m_latestTick->discontinuityID;
                }
                emit self->frameAvailable();
            },
            Qt::QueuedConnection);
    };
    try {
        while (true) {
            Request request;
            {
                std::unique_lock lock(m_mutex);
                const auto wakeReady = [&] {
                    return m_stop || m_request.serial != handledSerial ||
                           (m_request.playing && m_frames.size() < queueCap);
                };
                if (m_request.playing)
                    m_wake.wait_for(lock, std::chrono::milliseconds(4), wakeReady);
                else
                    m_wake.wait(lock, wakeReady);
                if (m_stop)
                    return;
                request = m_request;
                if (request.serial == handledSerial &&
                    (!request.playing || m_frames.size() >= queueCap))
                    continue;
            }
            if (request.serial != handledSerial) {
                handledSerial = request.serial;
                previousTime.reset();
                double liveTarget = request.target;
                if (request.playing) {
                    std::lock_guard lock(m_mutex);
                    liveTarget = m_clockTarget;
                }
                const double target = localTime(liveTarget, m_duration);
                const auto t0 = std::chrono::steady_clock::now();
                // O(1) keyframe jump first: lands in ~10-15ms regardless of external video GOP length.
                auto frame = reader->seekKeyframeAt(target);
                const double seekMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                        .count();
                if (seekMs > 80.0) {
                    writeWallpaperDiag(QStringLiteral("[seek-slow] target=%1s playing=%2 ms=%3")
                                           .arg(target, 0, 'f', 2)
                                           .arg(request.playing ? 1 : 0)
                                           .arg(seekMs, 0, 'f', 1));
                }
                bool superseded = false;
                bool firstPrime = false;
                {
                    std::lock_guard lock(m_mutex);
                    superseded = (m_request.serial != handledSerial);
                    firstPrime = !m_isPrimed;
                    m_isPrimed = true;
                    if (!superseded) {
                        if (request.playing && frame && m_duration > 0) {
                            // Lock looping phase to the landed keyframe so playback continues
                            // smoothly at 1x without intra-GOP catch-up stalls or secondary seeks.
                            const double landedTime = frame->presentationTime100ns / 1e7;
                            m_phaseOffset = signedLoopDelta(landedTime, m_clockTarget, m_duration);
                        } else {
                            m_phaseOffset = 0.0;
                        }
                        m_completedSerial = request.serial;
                    }
                }
                if (superseded)
                    continue;
                if (frame)
                    publish(*frame, true);
                if (frame || firstPrime)
                    notifyFrameReady(firstPrime);
                continue;
            }

            // Catch up circular decode lag BEFORE materializing GPU/CPU pixels using
            // zero-conversion skipNextFrame(), matching PlaybackEngine::VideoStream.
            double effectiveClock = 0;
            double frameInt = 1.0 / 30;
            bool isPlayingNow = false;
            {
                std::lock_guard lock(m_mutex);
                effectiveClock = localTime(m_clockTarget + m_phaseOffset, m_duration);
                frameInt = m_frameInterval;
                isPlayingNow = m_request.playing;
            }
            std::optional<DecodedVideoFrame> next;
            bool relockPhase = false;
            if (isPlayingNow && m_duration > 0.2) {
                int lagSkipped = 0;
                for (int skipped = 0; skipped < 8; ++skipped) {
                    const auto peekPts = reader->peekNextPresentationTime100ns();
                    if (!peekPts)
                        break;
                    const double peekTime = *peekPts / 1e7;
                    // Only decimate frames that exceed the display's actual refresh rate
                    // (e.g. >62fps on 60Hz, >146fps on 144Hz, >242fps on 240Hz).
                    const bool decimateAboveDisplayHz =
                        (previousTime && peekTime > *previousTime &&
                         peekTime - *previousTime < minFrameSpacing);
                    const double lag = circularForwardLag(peekTime, effectiveClock, m_duration);
                    const bool mildLag =
                        (lagSkipped < 1 && lag > std::max(frameInt * 2.0, 0.03) && lag <= 0.25);
                    if (lag > 0.25 && lag < m_duration * 0.5) {
                        // Secondary background stream is hardware-decode bound under heavy load:
                        // re-lock phase instead of discarding 8 frames in a 3-4fps slideshow loop.
                        relockPhase = true;
                        break;
                    }
                    if (!decimateAboveDisplayHz && !mildLag)
                        break;
                    if (mildLag && !decimateAboveDisplayHz)
                        ++lagSkipped;
                    if (peekTime + lag >= m_duration - frameInt) {
                        previousTime.reset();
                        next = reader->seekKeyframeAt(0.0);
                        break;
                    }
                    if (!reader->skipNextFrame())
                        break;
                }
            }
            if (!next)
                next = reader->nextFrame();
            if (!next) {
                // Loop: wrap seamlessly back to keyframe 0.
                previousTime.reset();
                next = reader->seekKeyframeAt(0.0);
            }
            if (!next)
                return;
            {
                std::lock_guard lock(m_mutex);
                if (m_request.serial != handledSerial)
                    continue;
                if (relockPhase && m_duration > 0) {
                    const double landedTime = next->presentationTime100ns / 1e7;
                    m_phaseOffset = signedLoopDelta(landedTime, m_clockTarget, m_duration);
                }
            }
            publish(*next, false);
        }
    } catch (...) {
        return;
    }
}
} // namespace dogsc
