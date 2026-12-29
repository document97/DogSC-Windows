// Windows media engine behind EditorPlaybackController: the AVPlayer /
// AVPlayerItemVideoOutput counterpart. The screen transport carries the
// mixed system audio and microphone and is the master clock (the WASAPI
// device position); the camera transport is muted video on the host clock.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorPlaybackController.h"
#include "editor/TimelineAudio.h"
#include "render/SharedGpuFrame.h"
#include <atomic>
#include <memory>
#include <optional>
#include <thread>
namespace dogsc {
// A media file's first audio stream as interleaved float frames at a fixed
// rate and channel count, sample-accurate on the movie timeline.
class MediaFoundationAudioSource final : public AudioSampleSource {
  public:
    MediaFoundationAudioSource(const QString &path, int sampleRate, int channels);
    ~MediaFoundationAudioSource() override;
    void seek(double fileTime) override;
    int read(float *interleaved, int frames) override;

  private:
    struct State;
    std::unique_ptr<State> d;
};

// Shared-mode default render endpoint. Rendering is stereo; extra device
// channels receive silence.
class WasapiAudioOutput {
  public:
    using Render = std::function<void(float *stereo, int frames)>;
    WasapiAudioOutput();
    ~WasapiAudioOutput();
    int sampleRate() const;
    // Prefills the device buffer, then starts it on the host-time edge
    // (editorPlaybackUptime seconds).
    void start(Render render, double hostTime);
    void stop();
    // Seconds the device has actually played since the last start.
    double playedSeconds() const;
    bool isRunning() const;

  private:
    struct State;
    std::unique_ptr<State> d;
};

struct PlaybackVideoFrame {
    QImage image;
    double outputTime = 0;
    std::optional<SharedGpuFrame> gpuFrame;
};

// What the renderer pulls from: decoded pictures on the output clock.
class WindowsPlaybackVideoOutput : public EditorPlaybackVideoOutput {
  public:
    // The newest picture due at `itemTime` (copyPixelBuffer(forItemTime:)).
    virtual std::optional<PlaybackVideoFrame> frame(double itemTime) = 0;
};

EditorPlaybackController::TransportFactory windowsPlaybackTransportFactory();
// Exact full-size paused pictures through the composition tables.
EditorPlaybackController::PausedFrameDecoder windowsPausedFrameDecoder();
} // namespace dogsc
