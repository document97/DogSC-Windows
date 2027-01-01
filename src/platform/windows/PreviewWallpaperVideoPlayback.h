// DogSCApp/PreviewWallpaperVideoPlayback.swift on Windows. A silent looping
// decoder dedicated to the canvas background. It follows the editor's output
// clock and never creates a second animation clock that could drift from the
// recording and camera tracks. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorPlaybackController.h"
#include "render/SharedGpuFrame.h"
#include <QImage>
#include <QObject>
#include <QSize>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
namespace dogsc {
struct WallpaperVideoFrame {
    QImage image;
    std::optional<SharedGpuFrame> gpuFrame;
};
class PreviewWallpaperVideoPlayback : public QObject {
    Q_OBJECT
  public:
    explicit PreviewWallpaperVideoPlayback(QObject *parent = nullptr);
    ~PreviewWallpaperVideoPlayback() override;
    // An empty path stops and releases the decoder.
    void configure(const QString &path);
    void setMaxOutputSize(QSize maxSize);
    void synchronize(const std::optional<EditorPlaybackRenderTick> &);
    // The newest decoded picture due at `outputTime`, once per picture.
    std::optional<QImage> copyFrame(double outputTime);
    std::optional<WallpaperVideoFrame> copyWallpaperFrame(double outputTime);
    void invalidate();
    double duration() const;
    // The movie's local time for an output time (it loops).
    static double localTime(double outputTime, double duration);
  signals:
    // A primed or exact paused picture became available.
    void frameAvailable();

  private:
    struct Frame {
        QImage image;
        std::optional<SharedGpuFrame> gpuFrame;
        double time = 0;
    };
    struct Request {
        quint64 serial = 0;
        double target = 0;
        bool playing = false;
    };
    QString m_path;
    std::thread m_worker;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    QSize m_maxOutputSize;
    Request m_request;
    quint64 m_completedSerial = 0;
    double m_clockTarget = 0;
    double m_phaseOffset = 0;
    bool m_usesHardwareDecode = false;
    std::deque<Frame> m_frames;
    double m_duration = 0, m_frameInterval = 1.0 / 30;
    bool m_isPrimed = false;
    // Main-thread state.
    std::optional<quint64> m_lastDiscontinuityID;
    std::optional<EditorPlaybackRenderTick> m_latestTick;
    std::optional<double> m_lastCopiedTime, m_lastRequestedTarget;
    std::chrono::steady_clock::time_point m_lastPlaybackSeekSteady{};
    bool m_running = false;
    void run(QString path);
    void applySynchronization(const EditorPlaybackRenderTick &, bool force);
    void requestSeek(double target, bool playing);
};
} // namespace dogsc
