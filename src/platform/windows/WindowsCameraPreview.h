#pragma once
#include "core/CaptureConfiguration.h"
#include <QImage>
#include <QMutex>
#include <QSize>
#include <functional>
#include <memory>
#include <optional>
namespace dogsc {
namespace CameraPreviewFrames {
// The live bubble never needs a full camera frame: an NV12 image is
// subsampled straight into RGB at most maxEdge pixels on its long side.
QImage fromNv12(const uchar *data, int stride, int width, int height, int maxEdge = 480);
// A picture-in-picture camera does not need 4K: among landscape formats the
// most pixels within the 1080p class, else the largest landscape one.
// Portrait-only devices keep their own orientation.
std::optional<int> preferredFormatIndex(const QVector<QSize> &dimensions, bool prefersLandscape = true);
} // namespace CameraPreviewFrames

// Reads one camera for the setup bubble on its own thread. Only the newest
// frame matters; nothing is queued. The recorder owns the device during a
// take, so the preview is stopped before recording opens it.
class WindowsCameraPreview {
  public:
    struct Callbacks {
        std::function<void(QSize size, double frameRate)> format;
        std::function<void(const QImage &frame, QSize source)> frame;
        std::function<void(const QString &message)> failed;
    };
    WindowsCameraPreview();
    ~WindowsCameraPreview();
    // deviceId is the MF symbolic link. Returns at once.
    void start(const QString &deviceId, std::optional<CameraCaptureResolution> requested, Callbacks);
    // Thread-safe; returns once the device is released.
    void stop();

  private:
    struct State;
    QMutex m_mutex;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
