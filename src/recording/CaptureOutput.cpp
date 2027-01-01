#include "recording/CaptureOutput.h"
#include <cmath>
#include <limits>
namespace dogsc {
namespace {
constexpr double noOffset = std::numeric_limits<double>::quiet_NaN();
double systemWallClock() {
    using namespace std::chrono;
    return duration<double>(system_clock::now().time_since_epoch()).count();
}
std::runtime_error terminal(const QString &message) {
    return std::runtime_error(message.toStdString());
}
} // namespace

ScreenRecorderError::ScreenRecorderError(Kind kind, QString reason)
    : std::runtime_error(message(kind, reason).toStdString()), kind(kind),
      reason(std::move(reason)) {}

QString ScreenRecorderError::message(Kind kind, const QString &reason) {
    switch (kind) {
    case Kind::alreadyActive:
        return QStringLiteral("录制器已经绑定到另一次录制，不能重复启动。");
    case Kind::runNotActive:
        return QStringLiteral("这次录制已结束或已被替换。");
    case Kind::permissionDenied:
        return QStringLiteral("没有屏幕录制权限。请在系统设置中允许后重新启动。");
    case Kind::noDisplay:
        return QStringLiteral("没有找到可录制的显示器。");
    case Kind::displayUnavailable:
        return QStringLiteral("已选择的显示器已断开，请重新选择。");
    case Kind::noWindow:
        return QStringLiteral("没有找到所选窗口，请重新选择。");
    case Kind::unsupportedSource:
        return QStringLiteral("此录制源不能由屏幕录制器处理。");
    case Kind::invalidArea:
        return QStringLiteral("录制区域无效，请重新选择。");
    case Kind::cannotCreateWriter:
        return QStringLiteral("无法创建视频写入器。");
    case Kind::noFrames:
        return QStringLiteral("没有收到可写入的视频帧。");
    case Kind::recordingFailed:
        return QStringLiteral("屏幕录制写入失败：%1").arg(reason);
    }
    return {};
}

bool PendingSampleGate::claim() {
    std::lock_guard lock(m_mutex);
    if (m_pending >= m_limit) {
        ++m_dropped;
        return false;
    }
    ++m_pending;
    return true;
}

void PendingSampleGate::complete() {
    std::lock_guard lock(m_mutex);
    m_pending = std::max(m_pending - 1, 0);
}

qint64 PendingSampleGate::droppedCount() const {
    std::lock_guard lock(m_mutex);
    return m_dropped;
}

QJsonObject AudioCaptureDiagnostics::encode() const {
    return {{"receivedSampleBuffers", receivedSampleBuffers},
            {"appendedSampleBuffers", appendedSampleBuffers},
            {"ingressDrops", ingressDrops},
            {"writerBackpressureDrops", writerBackpressureDrops},
            {"invalidTimestampDrops", invalidTimestampDrops},
            {"nonMonotonicTimestampDrops", nonMonotonicTimestampDrops},
            {"formatChangeDrops", formatChangeDrops},
            {"otherDrops", otherDrops},
            {"elapsed", elapsed},
            {"maximumSampleInterval", maximumSampleInterval}};
}

CaptureOutput::CaptureOutput(std::unique_ptr<CaptureSampleSink> sink, int targetFrameRate,
                             ScreenRecorderRunToken run,
                             std::function<void(const CaptureOutputTerminalEvent &)> onTerminal,
                             WallClock wallClock)
    : m_sink(std::move(sink)), m_targetFrameRate(std::max(targetFrameRate, 1)), m_run(run),
      m_onTerminalFailure(std::move(onTerminal)),
      m_wallClock(wallClock ? std::move(wallClock) : WallClock(systemWallClock)),
      m_markerTimeOffset(noOffset) {
    m_worker = std::thread([this] { workerLoop(); });
}

CaptureOutput::~CaptureOutput() {
    {
        std::lock_guard lock(m_queueMutex);
        m_stopping = true;
    }
    m_queueChanged.notify_all();
    m_worker.join();
}

void CaptureOutput::post(std::function<void()> job) {
    {
        std::lock_guard lock(m_queueMutex);
        m_queue.push_back(std::move(job));
    }
    m_queueChanged.notify_all();
}

void CaptureOutput::workerLoop() {
    m_sink->attachWorkerThread();
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock lock(m_queueMutex);
            m_queueChanged.wait(lock, [this] { return m_stopping || !m_queue.empty(); });
            if (m_queue.empty()) break;
            job = std::move(m_queue.front());
            m_queue.pop_front();
        }
        job();
    }
    m_sink->detachWorkerThread();
}

template <class F> auto CaptureOutput::sync(F &&f) -> decltype(f()) {
    std::packaged_task<decltype(f())()> task(std::forward<F>(f));
    auto result = task.get_future();
    post([&task] { task(); });
    return result.get();
}

void CaptureOutput::drain() {
    sync([] {});
}

void CaptureOutput::submitVideo(CaptureVideoSample sample) {
    if (!m_videoIngress.claim()) return;
    const double receivedAt = m_wallClock();
    post([this, sample = std::move(sample), receivedAt] {
        if (!m_isFinishing && !m_terminalError) appendVideo(sample, receivedAt);
        m_videoIngress.complete();
    });
}

void CaptureOutput::submitAudio(CaptureAudioSample sample) {
    if (!m_audioIngress.claim()) return;
    post([this, sample = std::move(sample)] {
        if (!m_isFinishing && !m_terminalError) appendAudio(sample);
        m_audioIngress.complete();
    });
}

std::optional<double> CaptureOutput::recordedSourceTime(double hostTime) const {
    const double offset = m_markerTimeOffset.load();
    if (std::isnan(offset) || !std::isfinite(hostTime)) return std::nullopt;
    return std::max(hostTime - offset, 0.0);
}

void CaptureOutput::publishMarkerTimeOffset() {
    const double offset =
        m_sessionStartRawTime ? *m_sessionStartRawTime + m_accumulatedPauseDuration : noOffset;
    m_markerTimeOffset = std::isfinite(offset) ? offset : noOffset;
}

// After resume, the first sample (video or audio) closes the paused gap minus
// one nominal frame so the output timeline stays continuous.
void CaptureOutput::absorbResumeGap(double rawTime) {
    if (!m_isAwaitingResumeVideo || !m_pauseStartRawVideoTime) return;
    const double interruption = rawTime - *m_pauseStartRawVideoTime - 1.0 / m_targetFrameRate;
    if (std::isfinite(interruption) && interruption > 0) m_accumulatedPauseDuration += interruption;
    m_pauseStartRawVideoTime.reset();
    m_isAwaitingResumeVideo = false;
    publishMarkerTimeOffset();
}

void CaptureOutput::appendVideo(const CaptureVideoSample &sample, double receivedAt) {
    if (!sample.complete) {
        ++m_idleFrames;
        return;
    }
    const auto deliveredWallTimeCandidate =
        m_firstFrameWallTime ? std::nullopt : std::optional(receivedAt);
    const double raw = sample.hostTime;
    m_lastRawVideoTime = raw;
    if (m_isPaused) return;
    absorbResumeGap(raw);
    if (m_isAwaitingResumeVideo) return;
    if (!m_sessionStartRawTime) {
        m_sessionStartRawTime = raw;
        publishMarkerTimeOffset();
    }
    const double presentationTime = raw - (m_accumulatedPauseDuration + *m_sessionStartRawTime);
    if (!std::isfinite(presentationTime)) return;
    if (m_lastReceivedVideoTime && presentationTime < *m_lastReceivedVideoTime) {
        ++m_writerDroppedFrames;
        return;
    }
    ++m_receivedFrames;
    if (m_lastReceivedVideoTime) {
        const double interval = presentationTime - *m_lastReceivedVideoTime;
        if (std::isfinite(interval) && interval > 0) {
            m_maximumFrameInterval = std::max(m_maximumFrameInterval, interval);
            // Bound interval history to O(1) memory for multi-hour 60fps recordings.
            constexpr qsizetype kMaxFrameIntervalSamples = 8192;
            if (m_frameIntervals.size() < kMaxFrameIntervalSamples) {
                m_frameIntervals.append(interval);
            } else {
                const qsizetype slot =
                    static_cast<qsizetype>(m_receivedFrames % quint64(kMaxFrameIntervalSamples));
                m_frameIntervals[slot] = interval;
            }
        }
    }
    m_lastReceivedVideoTime = presentationTime;
    if (!m_hasStartedSession) {
        if (!m_sink->start(presentationTime)) {
            recordTerminalFailure(m_sink->error().value_or(QStringLiteral("编码器无法开始写入")),
                                  CaptureOutputTerminalStage::writerStart);
            return;
        }
        m_hasStartedSession = true;
    }
    if (m_sink->failed()) {
        recordTerminalFailure(m_sink->error().value_or(QStringLiteral("视频编码器已失效")),
                              CaptureOutputTerminalStage::videoAppend);
        return;
    }
    if (!m_sink->readyForVideo()) {
        ++m_writerDroppedFrames;
        return;
    }
    if (m_sink->appendVideo(sample, presentationTime)) {
        ++m_deliveredFrames;
        if (!m_firstFrameWallTime && deliveredWallTimeCandidate) {
            m_firstFrameWallTime = deliveredWallTimeCandidate;
            if (auto waiter = std::exchange(m_firstFrameWaiter, nullptr))
                waiter->set_value(*m_firstFrameWallTime);
        }
    } else {
        ++m_writerDroppedFrames;
        if (m_sink->failed() || m_sink->error())
            recordTerminalFailure(m_sink->error().value_or(QStringLiteral("视频帧写入失败")),
                                  CaptureOutputTerminalStage::videoAppend);
    }
}

void CaptureOutput::appendAudio(const CaptureAudioSample &sample) {
    if (m_isPaused || !m_hasStartedSession || !m_sink->hasAudio()) return;
    ++m_receivedAudioBuffers;
    if (!sample.dataReady) {
        ++m_audioOtherDrops;
        return;
    }
    // System audio is auxiliary: once it fails or changes format it is
    // dropped for the rest of the run instead of failing the video.
    if (m_audioDegraded) {
        ++m_droppedAudioSamples;
        ++m_audioOtherDrops;
        return;
    }
    if (m_expectedAudioFormat && *m_expectedAudioFormat != sample.format) {
        m_audioDegraded = true;
        ++m_droppedAudioSamples;
        ++m_audioFormatChangeDrops;
        return;
    }
    if (!m_expectedAudioFormat) m_expectedAudioFormat = sample.format;
    absorbResumeGap(sample.hostTime);
    const double raw = sample.hostTime;
    if (!std::isfinite(raw)) {
        ++m_droppedAudioSamples;
        ++m_audioInvalidTimestampDrops;
        return;
    }
    if (m_lastDiagnosticAudioTime && !m_skipsNextAudioDiagnosticInterval)
        m_maximumAudioSampleInterval =
            std::max(m_maximumAudioSampleInterval, raw - *m_lastDiagnosticAudioTime);
    if (!m_firstAudioTime) m_firstAudioTime = raw;
    m_lastDiagnosticAudioTime = raw;
    m_skipsNextAudioDiagnosticInterval = false;
    if (!m_sessionStartRawTime) {
        ++m_droppedAudioSamples;
        ++m_audioOtherDrops;
        return;
    }
    const double audioTime = raw - (m_accumulatedPauseDuration + *m_sessionStartRawTime);
    if (m_lastAudioTime && audioTime < *m_lastAudioTime) {
        ++m_droppedAudioSamples;
        ++m_audioNonMonotonicDrops;
        return;
    }
    if (m_lastReceivedVideoTime && *m_lastReceivedVideoTime - audioTime > 2.0) {
        m_audioDegraded = true;
        ++m_droppedAudioSamples;
        ++m_audioOtherDrops;
        return;
    }
    m_lastAudioTime = audioTime;
    if (m_sink->failed()) {
        recordTerminalFailure(m_sink->error().value_or(QStringLiteral("系统声音编码器已失效")),
                              CaptureOutputTerminalStage::audioAppend);
        return;
    }
    if (!m_sink->readyForAudio()) {
        ++m_droppedAudioSamples;
        ++m_audioBackpressureDrops;
        return;
    }
    if (!m_sink->appendAudio(sample, audioTime)) {
        if (m_sink->failed() || m_sink->error()) {
            recordTerminalFailure(m_sink->error().value_or(QStringLiteral("系统声音写入失败")),
                                  CaptureOutputTerminalStage::audioAppend);
        } else {
            m_audioDegraded = true;
            ++m_droppedAudioSamples;
            ++m_audioOtherDrops;
        }
        return;
    }
    ++m_appendedAudioBuffers;
}

void CaptureOutput::recordTerminalFailure(const QString &error, CaptureOutputTerminalStage stage) {
    if (!m_terminalState.claim(stage)) return;
    const CaptureOutputTerminalFailure failure{stage, error};
    m_terminalError = failure.message();
    failFirstFrameWaiter(*m_terminalError);
    if (m_onTerminalFailure) m_onTerminalFailure({m_run, stage, *m_terminalError});
}

void CaptureOutput::failFirstFrameWaiter(const QString &error) {
    if (auto waiter = std::exchange(m_firstFrameWaiter, nullptr))
        waiter->set_exception(std::make_exception_ptr(terminal(error)));
}

void CaptureOutput::setPaused(bool paused) {
    const double requestedAt = m_wallClock();
    sync([&] {
        if (m_isFinishing || m_isPaused == paused) return;
        if (paused) {
            m_isPaused = true;
            m_markerTimeOffset = noOffset;
            m_skipsNextAudioDiagnosticInterval = true;
            m_pauseStartRawVideoTime = m_lastRawVideoTime;
            m_pauseStartWallTime = requestedAt;
        } else {
            m_isPaused = false;
            m_isAwaitingResumeVideo = m_pauseStartRawVideoTime.has_value();
            if (!m_isAwaitingResumeVideo) publishMarkerTimeOffset();
            if (m_pauseStartWallTime) {
                m_accumulatedPausedWallDuration += std::max(requestedAt - *m_pauseStartWallTime, 0.0);
                m_pauseStartWallTime.reset();
            }
        }
    });
}

std::optional<FrameRateMeasurement> CaptureOutput::finish() {
    const double requestedEnd = m_wallClock();
    sync([&] {
        if (m_isFinishing)
            throw ScreenRecorderError(ScreenRecorderError::Kind::recordingFailed,
                                      QStringLiteral("录制文件正在结束写入"));
        m_isFinishing = true;
        m_captureEndWallTime = requestedEnd;
        if (m_terminalError) {
            m_sink->cancel();
            throw terminal(*m_terminalError);
        }
        if (!m_hasStartedSession) {
            m_sink->cancel();
            throw ScreenRecorderError(ScreenRecorderError::Kind::noFrames);
        }
    });
    // A hung encoder must not hold the stop flow; the sink outlives us if needed.
    auto done = std::make_shared<std::promise<bool>>();
    auto finished = done->get_future();
    std::thread([sink = m_sink, done] {
        try {
            done->set_value(sink->finish());
        } catch (...) {
            done->set_value(false);
        }
    }).detach();
    if (finished.wait_for(finishWritingTimeout) != std::future_status::ready) {
        m_sink->cancel();
        throw ScreenRecorderError(ScreenRecorderError::Kind::recordingFailed,
                                  QStringLiteral("编码器没有在期限内完成文件写入"));
    }
    if (!finished.get())
        throw terminal(m_sink->error().value_or(
            ScreenRecorderError::message(ScreenRecorderError::Kind::recordingFailed,
                                         QStringLiteral("编码器没有完成文件写入"))));
    return sync([&] { return measurement(std::nullopt, true); });
}

std::optional<FrameRateMeasurement> CaptureOutput::currentMeasurement() {
    const double at = m_wallClock();
    return sync([&] { return measurement(at, false); });
}

qint64 CaptureOutput::droppedAudioSamples() {
    return sync([&] { return m_droppedAudioSamples + m_audioIngress.droppedCount(); });
}

std::optional<AudioCaptureDiagnostics> CaptureOutput::currentAudioDiagnostics() {
    return sync([&]() -> std::optional<AudioCaptureDiagnostics> {
        const qint64 ingress = m_audioIngress.droppedCount();
        if (m_receivedAudioBuffers == 0 && m_appendedAudioBuffers == 0 && ingress == 0)
            return std::nullopt;
        const double elapsed =
            m_firstAudioTime && m_lastDiagnosticAudioTime
                ? std::max(*m_lastDiagnosticAudioTime - *m_firstAudioTime -
                               m_accumulatedPauseDuration,
                           0.0)
                : 0;
        return AudioCaptureDiagnostics{m_receivedAudioBuffers + ingress,
                                       m_appendedAudioBuffers,
                                       ingress,
                                       m_audioBackpressureDrops,
                                       m_audioInvalidTimestampDrops,
                                       m_audioNonMonotonicDrops,
                                       m_audioFormatChangeDrops,
                                       m_audioOtherDrops,
                                       elapsed,
                                       m_maximumAudioSampleInterval};
    });
}

std::optional<QString> CaptureOutput::currentTerminalError() {
    return sync([&] { return m_terminalError; });
}

void CaptureOutput::failStartup(const QString &error) {
    post([this, error] {
        if (m_terminalError || m_isFinishing) return;
        m_terminalError = error;
        failFirstFrameWaiter(error);
    });
}

double CaptureOutput::waitForFirstFrame(std::chrono::milliseconds timeout) {
    std::shared_ptr<std::promise<double>> waiter;
    const auto ready = sync([&]() -> std::optional<double> {
        if (m_terminalError) throw terminal(*m_terminalError);
        if (m_firstFrameWallTime) return m_firstFrameWallTime;
        if (m_firstFrameWaiter)
            throw ScreenRecorderError(ScreenRecorderError::Kind::recordingFailed,
                                      QStringLiteral("正在等待首帧"));
        waiter = m_firstFrameWaiter = std::make_shared<std::promise<double>>();
        return std::nullopt;
    });
    if (ready) return *ready;
    auto future = waiter->get_future();
    if (future.wait_for(timeout) != std::future_status::ready) {
        sync([&] {
            if (m_firstFrameWaiter == waiter) m_firstFrameWaiter.reset();
        });
        // A frame may have landed between the timeout and the reset.
        if (future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            throw ScreenRecorderError(ScreenRecorderError::Kind::noFrames);
    }
    return future.get();
}

std::optional<double> CaptureOutput::firstFrameHostTime() {
    return sync([&] { return m_sessionStartRawTime; });
}

// Wall time, not PTS span: timestamp jitter overstates instantaneous rates.
// Encoder drain after stop and paused intervals do not count as capture time.
std::optional<FrameRateMeasurement> CaptureOutput::measurement(std::optional<double> at,
                                                               bool includeIntervalDiagnostics) {
    if (!m_firstFrameWallTime) return std::nullopt;
    const double end = m_captureEndWallTime.value_or(at.value_or(m_wallClock()));
    const double activePause = m_pauseStartWallTime ? std::max(end - *m_pauseStartWallTime, 0.0) : 0;
    const double elapsed =
        end - *m_firstFrameWallTime - m_accumulatedPausedWallDuration - activePause;
    if (!(elapsed > 0) || m_receivedFrames + m_idleFrames == 0) return std::nullopt;
    FrameRateMeasurement result;
    result.target = m_targetFrameRate;
    result.receivedFrames = m_receivedFrames;
    result.deliveredFrames = m_deliveredFrames;
    result.writerDroppedFrames = m_writerDroppedFrames + m_videoIngress.droppedCount();
    result.idleFrames = m_idleFrames;
    result.elapsed = elapsed;
    result.maxFrameInterval = m_maximumFrameInterval;
    if (includeIntervalDiagnostics)
        result.intervalDiagnostics = FrameIntervalDiagnostics::consuming(m_frameIntervals);
    return result;
}
} // namespace dogsc
