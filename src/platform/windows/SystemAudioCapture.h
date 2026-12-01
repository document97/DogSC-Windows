#pragma once
#include "recording/CaptureOutput.h"
#include <functional>
#include <memory>
namespace dogsc {
// WASAPI loopback of everything the default output device plays, or of one
// process tree (Windows 10 2004+). Delivered as 48 kHz stereo float with
// payloads of PcmCaptureBuffer and QPC host times. Silence is synthesized
// while nothing plays so the audio clock keeps pace with video.
class SystemAudioCapture {
  public:
    static constexpr CaptureAudioFormat format{48000, 2, 32, true};
    using Sink = std::function<void(CaptureAudioSample)>;
    SystemAudioCapture();
    ~SystemAudioCapture();
    // Throws std::runtime_error when the endpoint cannot be opened.
    // When processId is set, captures either ONLY that process tree
    // (excludeProcess == false) or ALL system audio EXCEPT that process tree
    // (excludeProcess == true) via Windows 10 2004+ WASAPI Process Loopback.
    void start(std::optional<quint32> processId, Sink sink, bool excludeProcess = false);
    void stop();
    std::optional<QString> error() const;

  private:
    struct State;
    std::shared_ptr<State> m_state;
};
} // namespace dogsc
