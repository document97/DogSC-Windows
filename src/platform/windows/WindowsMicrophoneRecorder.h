#pragma once
#include "recording/CaptureOutput.h"
#include <QMutex>
#include <functional>
#include <memory>
#include <stdexcept>
namespace dogsc {
struct MicrophoneRecorderError : std::runtime_error {
    enum class Kind { permissionDenied, recordingFailed };
    Kind kind;
    QString reason;
    explicit MicrophoneRecorderError(Kind, QString reason = {});
};
// WASAPI capture of one input endpoint into microphone.m4a (AAC 48 kHz
// stereo). Level monitoring runs without recording; recording starts once the
// first sample is written and maps host time through pauses.
class WindowsMicrophoneRecorder {
  public:
    using UnexpectedStop = std::function<void(const QString &message)>;
    WindowsMicrophoneRecorder();
    ~WindowsMicrophoneRecorder();
    void setUnexpectedStop(UnexpectedStop);
    // deviceId is an MMDevice endpoint id; empty uses the default input.
    void startMonitoring(const QString &deviceId = {});
    void stopMonitoring();
    double normalizedInputLevel() const;
    // Blocks until the first sample is written (5 s). Throws MicrophoneRecorderError.
    void start(const QString &outputPath, const QString &deviceId = {});
    // Finalizes the file (10 s). Throws MicrophoneRecorderError.
    void stop();
    void pause();
    void resume();
    std::optional<double> recordedSourceTime(double hostTime) const;
    std::optional<double> recordingStartedAt() const; // wall seconds since the epoch
    std::optional<AudioCaptureDiagnostics> captureDiagnostics() const;

    static double normalizedLevel(double decibels);
    static std::optional<double> inputLevel(const float *samples, qsizetype count);

  private:
    struct State;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
