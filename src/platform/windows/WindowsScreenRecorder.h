#pragma once
#include "recording/CaptureOutput.h"
#include "recording/RecordingRun.h"
#include <QMutex>
#include <functional>
#include <memory>
namespace dogsc {
struct ScreenRecordingStart {
    double firstFrameWallTime = 0, firstFrameHostTime = 0;
    QSize encodedSize;
};
struct ScreenRecordingStop {
    QString outputPath;
    std::optional<FrameRateMeasurement> measurement;
    std::optional<AudioCaptureDiagnostics> systemAudio;
};
// Display / window / area recording through Windows Graphics Capture into
// CaptureOutput, with system audio in the same file. One run at a time.
class WindowsScreenRecorder {
  public:
    using UnexpectedStop = std::function<void(const QUuid &runId, const QString &message)>;
    WindowsScreenRecorder();
    ~WindowsScreenRecorder();
    // Blocks until the first frame is written. Throws ScreenRecorderError.
    ScreenRecordingStart start(const RecordingRun &, const QString &outputPath, UnexpectedStop);
    void setPaused(const QUuid &runId, bool paused);
    void setSurfaceVisibility(const QUuid &runId, bool hidesDesktopFiles, bool hidesDock);
    ScreenRecordingStop stop(const QUuid &runId);
    std::optional<double> recordedSourceTime(double hostTime) const;
    std::optional<FrameRateMeasurement> currentMeasurement();
    std::optional<AudioCaptureDiagnostics> currentAudioDiagnostics();
    // The encoded size for a source size under the configuration's codec and limit.
    static QSize encodedSize(QSize source, const CaptureConfiguration &);

  private:
    struct Run;
    mutable QMutex m_mutex;
    ScreenRecorderRunSafetyState m_safety;
    std::shared_ptr<Run> m_run;
};
} // namespace dogsc
