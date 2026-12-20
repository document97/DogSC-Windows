#pragma once
#include "core/CaptureConfiguration.h"
#include "recording/ScreenRecorderRunSafety.h"
#include <QJsonObject>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace dogsc {
struct ScreenRecorderError : std::runtime_error {
    enum class Kind {
        alreadyActive,
        runNotActive,
        permissionDenied,
        noDisplay,
        displayUnavailable,
        noWindow,
        unsupportedSource,
        invalidArea,
        cannotCreateWriter,
        noFrames,
        recordingFailed
    };
    Kind kind;
    QString reason;
    explicit ScreenRecorderError(Kind, QString reason = {});
    static QString message(Kind, const QString &reason);
};
// Bounded hand-off from the capture callback thread to the writer thread.
class PendingSampleGate {
  public:
    explicit PendingSampleGate(int limit) : m_limit(std::max(limit, 1)) {}
    bool claim();
    void complete();
    qint64 droppedCount() const;

  private:
    mutable std::mutex m_mutex;
    int m_limit, m_pending = 0;
    qint64 m_dropped = 0;
};
struct AudioCaptureDiagnostics {
    bool operator==(const AudioCaptureDiagnostics &) const = default;
    qint64 receivedSampleBuffers = 0, appendedSampleBuffers = 0, ingressDrops = 0,
           writerBackpressureDrops = 0, invalidTimestampDrops = 0, nonMonotonicTimestampDrops = 0,
           formatChangeDrops = 0, otherDrops = 0;
    double elapsed = 0, maximumSampleInterval = 0;
    QJsonObject encode() const;
};
// Times are seconds on the capture host clock (QPC based on Windows).
struct CaptureVideoSample {
    double hostTime = 0;
    // Idle/incomplete frames (no new content) count toward diagnostics only.
    bool complete = true;
    std::shared_ptr<void> payload;
};
struct CaptureAudioFormat {
    bool operator==(const CaptureAudioFormat &) const = default;
    int sampleRate = 0, channels = 0, bitsPerSample = 0;
    bool isFloat = false;
};
struct CaptureAudioSample {
    double hostTime = 0;
    CaptureAudioFormat format;
    bool dataReady = true;
    std::shared_ptr<void> payload;
};
// The encoder behind CaptureOutput (Swift: AVAssetWriter and its inputs).
class CaptureSampleSink {
  public:
    virtual ~CaptureSampleSink() = default;
    // Called on the writer thread before the first and after the last call.
    virtual void attachWorkerThread() {}
    virtual void detachWorkerThread() {}
    virtual bool hasAudio() const = 0;
    virtual bool start(double firstPresentationTime) = 0;
    virtual bool failed() const = 0;
    virtual std::optional<QString> error() const = 0;
    virtual bool readyForVideo() = 0;
    virtual bool appendVideo(const CaptureVideoSample &, double presentationTime) = 0;
    virtual bool readyForAudio() = 0;
    virtual bool appendAudio(const CaptureAudioSample &, double presentationTime) = 0;
    // Blocks until the file is complete; false leaves the reason in error().
    virtual bool finish() = 0;
    virtual void cancel() = 0;
};
struct CaptureOutputTerminalEvent {
    ScreenRecorderRunToken run;
    CaptureOutputTerminalStage stage;
    QString message;
};
// Serial writer for one screen recording: pause offsets, monotonic timestamps,
// auxiliary system-audio degradation and frame-rate measurement.
class CaptureOutput {
  public:
    using WallClock = std::function<double()>; // seconds since the Unix epoch
    CaptureOutput(std::unique_ptr<CaptureSampleSink>, int targetFrameRate,
                  ScreenRecorderRunToken run,
                  std::function<void(const CaptureOutputTerminalEvent &)> onTerminalFailure,
                  WallClock wallClock = {});
    ~CaptureOutput();
    // Capture-thread entry points; samples beyond the ingress limit are dropped.
    void submitVideo(CaptureVideoSample);
    void submitAudio(CaptureAudioSample);
    void setPaused(bool paused);
    // Throws ScreenRecorderError or the terminal failure message.
    std::optional<FrameRateMeasurement> finish();
    std::optional<FrameRateMeasurement> currentMeasurement();
    std::optional<AudioCaptureDiagnostics> currentAudioDiagnostics();
    qint64 droppedAudioSamples();
    std::optional<QString> currentTerminalError();
    void failStartup(const QString &error);
    // Wall time of the first delivered frame. Throws noFrames on timeout.
    double waitForFirstFrame(std::chrono::milliseconds timeout = std::chrono::seconds(5));
    std::optional<double> firstFrameHostTime();
    // Lock-free for marker placement from any thread.
    std::optional<double> recordedSourceTime(double hostTime) const;
    // Waits until every queued sample has been processed (tests and stop).
    void drain();

    static constexpr auto finishWritingTimeout = std::chrono::seconds(15);

  private:
    template <class F> auto sync(F &&f) -> decltype(f());
    void post(std::function<void()>);
    void workerLoop();
    void appendVideo(const CaptureVideoSample &, double receivedAt);
    void appendAudio(const CaptureAudioSample &);
    void absorbResumeGap(double rawTime);
    void publishMarkerTimeOffset();
    void recordTerminalFailure(const QString &error, CaptureOutputTerminalStage);
    void failFirstFrameWaiter(const QString &error);
    std::optional<FrameRateMeasurement> measurement(std::optional<double> at,
                                                    bool includeIntervalDiagnostics);

    std::shared_ptr<CaptureSampleSink> m_sink; // shared with a finish that may outlive us
    const int m_targetFrameRate;
    const ScreenRecorderRunToken m_run;
    std::function<void(const CaptureOutputTerminalEvent &)> m_onTerminalFailure;
    WallClock m_wallClock;
    PendingSampleGate m_videoIngress{16}, m_audioIngress{32};

    std::mutex m_queueMutex;
    std::condition_variable m_queueChanged;
    std::deque<std::function<void()>> m_queue;
    bool m_stopping = false, m_busy = false;
    std::thread m_worker;

    // Writer-thread state.
    bool m_hasStartedSession = false, m_isFinishing = false;
    qint64 m_receivedFrames = 0, m_deliveredFrames = 0, m_writerDroppedFrames = 0,
           m_idleFrames = 0;
    qint64 m_droppedAudioSamples = 0, m_receivedAudioBuffers = 0, m_appendedAudioBuffers = 0,
           m_audioBackpressureDrops = 0, m_audioInvalidTimestampDrops = 0,
           m_audioNonMonotonicDrops = 0, m_audioFormatChangeDrops = 0, m_audioOtherDrops = 0;
    std::optional<double> m_firstAudioTime, m_lastDiagnosticAudioTime;
    double m_maximumAudioSampleInterval = 0;
    bool m_skipsNextAudioDiagnosticInterval = false;
    std::optional<double> m_lastReceivedVideoTime, m_lastRawVideoTime, m_lastAudioTime;
    std::optional<CaptureAudioFormat> m_expectedAudioFormat;
    bool m_audioDegraded = false;
    double m_maximumFrameInterval = 0;
    QVector<double> m_frameIntervals;
    bool m_isPaused = false, m_isAwaitingResumeVideo = false;
    std::optional<double> m_pauseStartRawVideoTime;
    double m_accumulatedPauseDuration = 0;
    std::optional<double> m_pauseStartWallTime;
    double m_accumulatedPausedWallDuration = 0;
    std::optional<double> m_sessionStartRawTime;
    std::optional<QString> m_terminalError;
    CaptureOutputTerminalState m_terminalState;
    std::optional<double> m_firstFrameWallTime, m_captureEndWallTime;
    std::shared_ptr<std::promise<double>> m_firstFrameWaiter;

    // NaN means "no offset" (paused or not started).
    std::atomic<double> m_markerTimeOffset;
};
} // namespace dogsc
