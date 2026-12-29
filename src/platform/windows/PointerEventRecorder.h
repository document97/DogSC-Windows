#pragma once
#include "core/PointerRecording.h"
#include <QDateTime>
#include <functional>
#include <memory>
namespace dogsc {
struct PointerRecordingStart {
    QDateTime wallTime;
    qint64 hostTime100ns = 0;
};
class PointerEventRecorder {
  public:
    using FrameProvider = std::function<std::optional<CompositionRect>()>;
    PointerEventRecorder();
    ~PointerEventRecorder();
    PointerEventRecorder(const PointerEventRecorder &) = delete;
    PointerEventRecorder &operator=(const PointerEventRecorder &) = delete;
    // Startup waits at most one second; submit on the capture startup worker.
    // Provider is sampled on the dedicated hook thread and must not enter the GUI.
    std::optional<PointerRecordingStart> start(FrameProvider, bool recordKeyboardHints = false,
                                               quintptr targetWindowHandle = 0);
    QVector<PointerEvent> stop();
    void pause();
    void resume();
    QString error() const;
    static FrameProvider fixed(CompositionRect);
    static FrameProvider trackedWindow(quintptr handle);

  private:
    struct State;
    std::unique_ptr<State> d;
};
} // namespace dogsc
