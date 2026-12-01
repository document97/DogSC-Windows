#pragma once
#include <QJsonObject>
#include <QMutex>
#include <QVector>
#include <optional>
namespace dogsc {
struct CameraFrameLayout {
    bool operator==(const CameraFrameLayout &) const = default;
    int width = 0, height = 0;
    quint32 pixelFormat = 0; // FOURCC
    int planeCount = 0;
    QVector<int> bytesPerRow;
    bool isStructurallyValid() const;
};
enum class CameraSystemDropReason { late, outOfBuffers, discontinuity, unknown };
struct CameraCaptureDiagnostics {
    bool operator==(const CameraCaptureDiagnostics &) const = default;
    qint64 receivedFrames = 0, appendedFrames = 0, systemLateDrops = 0,
           systemOutOfBufferDrops = 0, systemDiscontinuityDrops = 0, systemUnknownDrops = 0,
           encoderBackpressureDrops = 0, nonMonotonicTimestampDrops = 0, invalidSampleDrops = 0,
           normalizedFrames = 0, formatChanges = 0;
    std::optional<int> initialWidth, initialHeight, finalWidth, finalHeight;
    std::optional<quint32> initialPixelFormat, finalPixelFormat;
    std::optional<int> initialPlaneCount, finalPlaneCount;
    std::optional<QVector<int>> initialBytesPerRow, finalBytesPerRow;
    double elapsed = 0, maximumFrameInterval = 0;
    qint64 sessionInterruptionCount = 0, sessionRuntimeErrorCount = 0;
    qint64 systemDroppedFrames() const {
        return systemLateDrops + systemOutOfBufferDrops + systemDiscontinuityDrops +
               systemUnknownDrops;
    }
    qint64 applicationDroppedFrames() const {
        return encoderBackpressureDrops + nonMonotonicTimestampDrops + invalidSampleDrops;
    }
    double receivedFramesPerSecond() const {
        return elapsed > 0 && receivedFrames > 1 ? double(receivedFrames - 1) / elapsed : 0;
    }
    double appendedFramesPerSecond() const {
        return elapsed > 0 && appendedFrames > 1 ? double(appendedFrames - 1) / elapsed : 0;
    }
    QJsonObject encode() const;
    // Missing newer fields decode with neutral defaults.
    static CameraCaptureDiagnostics decode(const QJsonObject &);
};
// Counts capture events for one recording; times are host-clock seconds.
class CameraCaptureDiagnosticsAccumulator {
  public:
    void recordReceived(double hostTime, const CameraFrameLayout &);
    void recordSystemDrop(std::optional<double> hostTime, CameraSystemDropReason);
    void recordEncoderBackpressureDrop() {
        ++m_value.encoderBackpressureDrops;
    }
    void recordNonMonotonicTimestampDrop() {
        ++m_value.nonMonotonicTimestampDrops;
    }
    void recordInvalidSampleDrop() {
        ++m_value.invalidSampleDrops;
    }
    void recordNormalizedFrame() {
        ++m_value.normalizedFrames;
    }
    void recordAppendedFrame() {
        ++m_value.appendedFrames;
    }
    void recordSessionInterruption() {
        ++m_value.sessionInterruptionCount;
    }
    void recordSessionRuntimeError() {
        ++m_value.sessionRuntimeErrorCount;
    }
    // A deliberate pause is not a capture stall: the next sample starts a new run.
    void beginNewIntervalRun();
    std::optional<CameraCaptureDiagnostics> snapshot() const;

  private:
    void recordEvent(double hostTime);
    void finishCurrentIntervalRun();
    CameraCaptureDiagnostics m_value;
    double m_accumulatedElapsed = 0;
    std::optional<double> m_runFirst, m_runLast, m_lastReceived;
};
// Thread-safe per-recording lifecycle: the last completed snapshot stays
// readable after stop until the next recording begins.
class CameraCaptureDiagnosticsRecorder {
  public:
    void beginRecording();
    void finishRecording();
    template <typename F> void update(F &&f) {
        QMutexLocker lock(&m_mutex);
        if (m_current) f(*m_current);
    }
    std::optional<CameraCaptureDiagnostics> snapshot() const;

  private:
    mutable QMutex m_mutex;
    std::optional<CameraCaptureDiagnosticsAccumulator> m_current;
    std::optional<CameraCaptureDiagnostics> m_lastCompleted;
};
} // namespace dogsc
