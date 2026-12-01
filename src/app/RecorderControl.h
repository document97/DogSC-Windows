#pragma once
#include "core/RecorderProject.h"
#include "platform/windows/CaptureCatalog.h"
#include <QHash>
#include <functional>
#include <optional>
#include <stdexcept>
namespace dogsc {
// The source text in the current language (the installed AppLocalization).
QString appLocalized(const QString &source);
// The format the camera actually delivers once its first sample arrived.
struct CameraRuntimeFormat {
    bool operator==(const CameraRuntimeFormat &) const = default;
    int width = 0, height = 0;
    double frameRate = 0;
};

// Recording may only begin after every enabled live input produced real media.
// Selecting a camera is not readiness: permission, USB negotiation and the
// first delivered sample can all still be pending.
enum class RecorderCameraReadiness { disabled, preparing, ready };
inline RecorderCameraReadiness cameraReadiness(bool recordsCamera,
                                               const std::optional<CameraRuntimeFormat> &format) {
    if (!recordsCamera)
        return RecorderCameraReadiness::disabled;
    return format ? RecorderCameraReadiness::ready : RecorderCameraReadiness::preparing;
}

enum class RecorderStartAvailability { needsCaptureTarget, preparingCamera, ready };
inline RecorderStartAvailability startAvailability(bool hasCaptureTarget,
                                                   RecorderCameraReadiness camera) {
    if (!hasCaptureTarget)
        return RecorderStartAvailability::needsCaptureTarget;
    return camera == RecorderCameraReadiness::preparing ? RecorderStartAvailability::preparingCamera
                                                        : RecorderStartAvailability::ready;
}

// An explicit device ID is a concrete choice that never degrades to another
// device; the system default is consulted only when nothing was chosen.
struct CaptureInputDeviceResolutionError : std::runtime_error {
    CaptureInputDeviceResolutionError(CaptureInputDeviceRole role,
                                      std::optional<QString> requestedId);
    CaptureInputDeviceRole role;
    std::optional<QString> requestedId;
};
CaptureInputDeviceInfo resolveInputDevice(CaptureInputDeviceRole,
                                          const std::optional<QString> &requestedId,
                                          const QVector<CaptureInputDeviceInfo> &candidates);

// The single display-identity policy at every capture boundary: a requested ID
// is a privacy boundary and never falls back to another display.
template <typename Candidate, typename IdOf>
std::optional<Candidate> resolveCaptureDisplay(std::optional<quint32> requestedId,
                                               const QVector<Candidate> &candidates, IdOf idOf,
                                               std::optional<quint32> preferredDefaultId) {
    if (requestedId) {
        for (const auto &candidate : candidates)
            if (idOf(candidate) == requestedId)
                return candidate;
        return std::nullopt;
    }
    if (preferredDefaultId)
        for (const auto &candidate : candidates)
            if (idOf(candidate) == preferredDefaultId)
                return candidate;
    for (const auto &candidate : candidates)
        if (idOf(candidate))
            return candidate;
    return std::nullopt;
}

// Rejects completions of superseded device work: a USB camera can reconnect
// with the same ID while work for its previous connection is still pending.
enum class CaptureDeviceOperationDomain { catalogRefresh, camera, microphone };
struct CaptureDeviceOperationToken {
    bool operator==(const CaptureDeviceOperationToken &) const = default;
    CaptureDeviceOperationDomain domain = CaptureDeviceOperationDomain::catalogRefresh;
    quint64 generation = 0;
};
class CaptureDeviceGenerationState {
  public:
    CaptureDeviceOperationToken begin(CaptureDeviceOperationDomain domain) {
        auto next = m_generations.value(int(domain)) + 1;
        if (next == 0)
            next = 1;
        m_generations[int(domain)] = next;
        return {domain, next};
    }
    bool isCurrent(const CaptureDeviceOperationToken &token) const {
        return m_generations.value(int(token.domain)) == token.generation;
    }

  private:
    QHash<int, quint64> m_generations;
};

// A marker is a cue, not a frame sampler: key repeats within 0.3 s are ignored.
// Returns false when the marker was not added.
bool appendRecordingMarker(QVector<RecordingMarker> &markers, double sourceTime);

// Explicit writer drops shown on the recording bar. One isolated drop stays in
// the diagnostics only; a warning needs a real burst or drops in two windows
// in a row, and clears after five healthy windows.
struct RecordingQualityWarning {
    bool operator==(const RecordingQualityWarning &) const = default;
    QString title, recentDroppedFramesText, recentWriteHealthText, droppedFramesText;
    QString helpText() const;
    static RecordingQualityWarning make(qint64 recentWrittenFrames, qint64 recentDroppedFrames,
                                        double recentElapsed, qint64 totalDroppedFrames);
};
class RecordingQualityWarningMonitor {
  public:
    const std::optional<RecordingQualityWarning> &warning() const {
        return m_warning;
    }
    void consume(const std::optional<FrameRateMeasurement> &, bool isPaused);

  private:
    std::optional<RecordingQualityWarning> m_warning;
    std::optional<FrameRateMeasurement> m_previous;
    int m_consecutiveDropWindows = 0, m_healthyWindowsAfterWarning = 0;
};

// The persisted live-input choices (the same keys as the original).
namespace CaptureDevicePreferenceKey {
inline constexpr auto cameraEnabled = "capture.camera.enabled";
inline constexpr auto cameraId = "capture.camera.device-id";
inline constexpr auto cameraName = "capture.camera.device-name";
inline constexpr auto systemAudioEnabled = "capture.system-audio.enabled";
inline constexpr auto systemAudioScope = "capture.system-audio.scope";
inline constexpr auto microphoneEnabled = "capture.microphone.enabled";
inline constexpr auto microphoneId = "capture.microphone.device-id";
inline constexpr auto microphoneName = "capture.microphone.device-name";
} // namespace CaptureDevicePreferenceKey
} // namespace dogsc
