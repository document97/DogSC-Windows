#include "PreviewWallpaperVideoPlayback.h"
#include "VideoReader.h"
#include <QMetaObject>
#include <QPointer>
#include <cmath>
#include <objbase.h>
namespace dogsc {
namespace {
// Decoded pictures kept ahead of the output clock while playing (<= 2 so the 3-slot
// DXGI shared texture ring always has a free write slot).
constexpr size_t playbackLookahead = 2;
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
    m_path.clear();
    m_lastDiscontinuityID.reset();
    m_latestTick.reset();
    m_lastCopiedTime.reset();
    m_lastRequestedTarget.reset();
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
    const double target = localTime(tick.outputTime, duration());
    const auto current = m_lastCopiedTime;
    const bool discontinuity = m_lastDiscontinuityID != tick.discontinuityID;
    m_lastDiscontinuityID = tick.discontinuityID;
    if (!tick.isPlaying) {
        m_running = false;
        // Stationary updates coalesce into one exact seek.
        const double previous = m_lastRequestedTarget.value_or(current.value_or(NAN));
        if (force || discontinuity || !std::isfinite(previous) ||
            std::abs(previous - target) > 1.0 / 120)
            requestSeek(target, false);
        return;
    }
    const bool crossedLoopBoundary = current && target + .08 < *current;
    if (force || discontinuity || crossedLoopBoundary || !current ||
        std::abs(*current - target) > .25 || !m_running)
        requestSeek(target, true);
}

void PreviewWallpaperVideoPlayback::requestSeek(double target, bool playing) {
    m_running = playing;
    m_lastRequestedTarget = playing ? std::nullopt : std::optional(target);
    {
        std::lock_guard lock(m_mutex);
        m_request = {m_request.serial + 1, std::max(target, 0.0), playing};
    }
    m_wake.notify_all();
}

std::optional<WallpaperVideoFrame> PreviewWallpaperVideoPlayback::copyWallpaperFrame(double outputTime) {
    std::unique_lock lock(m_mutex);
    if (!(m_duration > 0) || m_frames.empty())
        return std::nullopt;
    const double target = localTime(outputTime, m_duration);
    std::optional<Frame> due;
    if (!m_request.playing) {
        // A paused seek leaves exactly the requested picture.
        due = m_frames.back();
    } else {
        while (!m_frames.empty() && m_frames.front().time <= target + m_frameInterval / 2) {
            due = std::move(m_frames.front());
            m_frames.pop_front();
        }
        if (due)
            m_frames.push_front(*due); // still the visible picture until superseded
    }
    lock.unlock();
    m_wake.notify_all();
    if (!due || (m_lastCopiedTime && *m_lastCopiedTime == due->time))
        return std::nullopt;
    m_lastCopiedTime = due->time;
    return WallpaperVideoFrame{std::move(due->image), std::move(due->gpuFrame)};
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
    try {
        reader = std::make_unique<VideoReader>(path);
        QSize maxSize;
        {
            std::lock_guard lock(m_mutex);
            maxSize = m_maxOutputSize;
        }
        reader->setMaxOutputSize(maxSize);
        reader->setSharedGpuOutputEnabled(true);
        reader->setInterruption([this] {
            std::lock_guard lock(m_mutex);
            return m_stop;
        });
        const double duration = reader->duration();
        const double fps = 30; // refined from the first two decoded pictures
        std::lock_guard lock(m_mutex);
        m_duration = std::max(duration, 0.0);
        m_frameInterval = 1 / fps;
    } catch (...) {
        // The inspector keeps the chosen file and export reports a precise
        // error; preview stays on the previously presented picture.
        return;
    }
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
    try {
        while (true) {
            Request request;
            {
                std::unique_lock lock(m_mutex);
                m_wake.wait(lock, [&] {
                    return m_stop || m_request.serial != handledSerial ||
                           (m_request.playing && m_frames.size() < playbackLookahead);
                });
                if (m_stop)
                    return;
                request = m_request;
            }
            if (request.serial != handledSerial) {
                handledSerial = request.serial;
                previousTime.reset();
                const double target = localTime(request.target, m_duration);
                // Playback joins near the target; a paused picture is exact.
                const auto frame =
                    reader->frameAt(target, request.playing ? 1.0 / 30 : 0);
                if (frame)
                    publish(*frame, true);
                bool firstPrime = false;
                {
                    std::lock_guard lock(m_mutex);
                    firstPrime = !m_isPrimed;
                    m_isPrimed = true;
                }
                if (frame || firstPrime)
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
                                    self->m_lastDiscontinuityID =
                                        self->m_latestTick->discontinuityID;
                            }
                            emit self->frameAvailable();
                        },
                        Qt::QueuedConnection);
                continue;
            }
            auto next = reader->nextFrame();
            if (!next) {
                // Loop: the editor clock wraps at the same boundary.
                previousTime.reset();
                next = reader->frameAt(0, 1.0 / 30);
            }
            if (!next)
                return;
            publish(*next, false);
        }
    } catch (...) {
        return;
    }
}
} // namespace dogsc
