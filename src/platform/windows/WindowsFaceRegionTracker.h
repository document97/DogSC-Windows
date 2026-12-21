// Asynchronous 10-12 Hz Windows WinRT FaceDetector tracker for natural camera
// beauty region masking. Runs on a single lazy background thread, never blocks
// preview/UI/export threads, and silently degrades to skin-gate fallback if
// WinRT FaceDetector is unavailable.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/CameraBeauty.h"
#include <QImage>
#include <QVector>
#include <memory>

namespace dogsc {

class WindowsFaceRegionTracker {
  public:
    WindowsFaceRegionTracker();
    ~WindowsFaceRegionTracker();
    WindowsFaceRegionTracker(const WindowsFaceRegionTracker &) = delete;
    WindowsFaceRegionTracker &operator=(const WindowsFaceRegionTracker &) = delete;

    // Non-blocking: throttles to ~11.8 Hz and drops overlapping frames while
    // a detection pass is already in flight.
    void submitFrame(const QImage &frame, double timeSeconds);

    // Non-blocking: advances temporal smoothing to `timeSeconds` using the
    // latest completed async detection (if any) and returns active regions.
    // Returns empty if no face has been tracked yet or FaceDetector is unsupported.
    QVector<CameraBeautyFaceRegion> regionsAt(double timeSeconds);

    // Clears temporal tracks and pending frames (e.g. on seek or source change).
    void reset();

    bool isSupported() const;

  private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace dogsc
