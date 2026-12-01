#pragma once
#include "core/CaptureConfiguration.h"
#include "recording/CameraCaptureDiagnostics.h"
#include <QImage>
#include <QMutex>
#include <functional>
#include <memory>
#include <stdexcept>
namespace dogsc {
struct CameraRecorderError : std::runtime_error {
    enum class Kind { permissionDenied, configurationFailed, recordingFailed };
    Kind kind;
    explicit CameraRecorderError(Kind, const QString &name = QStringLiteral("摄像头"),
                                 const QString &reason = {});
};
// Media Foundation capture of one camera into H.264. The file keeps the
// original camera-0001.mov name but holds an MPEG-4 (ISO BMFF) container.
// Frames are timed on the host clock so the track aligns like the original's
// synchronized sample writer, including pauses.
class WindowsCameraRecorder {
  public:
    using UnexpectedStop = std::function<void(const QString &message)>;
    // Small RGB frames for the live bubble while the recorder owns the camera.
    using PreviewSink = std::function<void(const QImage &frame, QSize source)>;
    WindowsCameraRecorder();
    ~WindowsCameraRecorder();
    void setUnexpectedStop(UnexpectedStop);
    void setPreviewSink(PreviewSink);
    // deviceId is the MF symbolic link. Blocks until the first frame is written (5 s).
    void start(const QString &outputPath, const QString &deviceId,
               std::optional<CameraCaptureResolution> resolution = {});
    void stop(); // finalizes within 10 s
    void pause();
    void resume();
    bool isRecording() const;
    // Current recording's counters, or the last completed one after stop.
    std::optional<CameraCaptureDiagnostics> captureDiagnostics() const;
    std::optional<double> recordedSourceTime(double hostTime) const;
    std::optional<double> firstFrameHostTime() const;
    std::optional<double> recordingStartedAt() const;
    std::optional<CameraCaptureResolution> configuredVideoDimensions() const;
    // Distinct native frame sizes, largest first.
    static QVector<CameraCaptureResolution> supportedResolutions(const QString &deviceId);

  private:
    struct State;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
