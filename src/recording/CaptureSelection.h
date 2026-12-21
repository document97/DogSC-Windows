#pragma once
#include "RecordingRun.h"
#include <functional>
namespace dogsc {
struct CaptureSelectionSession {
    bool operator==(const CaptureSelectionSession &) const = default;
    quint64 token = 0;
    CaptureSource source = CaptureSource::display;
};
// idle (no session) / selecting (session, no target) / ready (session + target).
struct CaptureSelectionState {
    bool operator==(const CaptureSelectionState &) const = default;
    std::optional<CaptureSelectionSession> session;
    std::optional<CaptureSelectionTarget> target;
    bool isIdle() const {
        return !session;
    }
    std::optional<CaptureSource> selectedSource() const {
        return session ? std::optional(session->source) : std::nullopt;
    }
    bool canStartRecording() const {
        return target.has_value();
    }
};
namespace CaptureSelectionReducer {
inline CaptureSelectionState choose(const CaptureSelectionState &, CaptureSource source,
                                    quint64 token) {
    return {CaptureSelectionSession{token, source}, std::nullopt};
}
inline CaptureSelectionState confirm(const CaptureSelectionState &state,
                                     const CaptureSelectionTarget &target, quint64 token) {
    if (!state.session || state.session->token != token ||
        state.session->source != target.source())
        return state;
    return {state.session, target};
}
inline CaptureSelectionState unlock(const CaptureSelectionState &state, quint64 token) {
    if (!state.session || state.session->token != token) return state;
    return {state.session, std::nullopt};
}
inline CaptureSelectionState cancel(const CaptureSelectionState &state, quint64 token) {
    if (!state.session || state.session->token != token) return state;
    return {};
}
} // namespace CaptureSelectionReducer
// Owns token issuance so callbacks from an older selector session cannot
// mutate the current selection.
class CaptureSelectionCoordinator {
  public:
    std::function<void(const CaptureSelectionState &)> onStateChange;
    const CaptureSelectionState &state() const {
        return m_state;
    }
    CaptureSelectionSession choose(CaptureSource source) {
        set(CaptureSelectionReducer::choose(m_state, source, ++m_nextToken));
        return *m_state.session;
    }
    bool confirm(const CaptureSelectionTarget &target, quint64 token) {
        return set(CaptureSelectionReducer::confirm(m_state, target, token));
    }
    bool unlock(quint64 token) {
        return set(CaptureSelectionReducer::unlock(m_state, token));
    }
    bool cancel(quint64 token) {
        return set(CaptureSelectionReducer::cancel(m_state, token));
    }
    // External lifecycle resets; never reuses the invalidated generation.
    bool reset() {
        return set({});
    }
    bool isCurrent(quint64 token) const {
        return m_state.session && m_state.session->token == token;
    }

  private:
    bool set(CaptureSelectionState state) {
        if (state == m_state) return false;
        m_state = std::move(state);
        if (onStateChange) onStateChange(m_state);
        return true;
    }
    CaptureSelectionState m_state;
    quint64 m_nextToken = 0;
};
// Disk and refresh-rate preflight shown before recording starts.
struct CaptureReadiness {
    std::optional<qint64> availableDiskBytes;
    qint64 estimatedOneMinuteBytes = 0;
    std::optional<int> displayRefreshRate;
    int targetFrameRate = 60;
    CaptureCodec captureCodec = CaptureCodec::hevc;
    bool hasSufficientDisk() const {
        return !availableDiskBytes || *availableDiskBytes >= estimatedOneMinuteBytes;
    }
    std::optional<QString> insufficientDiskMessage() const;
    bool displayCanShowTargetRate() const {
        return !displayRefreshRate || *displayRefreshRate >= targetFrameRate;
    }
    std::optional<QString> frameRateWarningText() const;
    static constexpr double kCompactWindowHevcBitrateFactor = 0.55;
    static qint64 estimatedRecordingBytes(QSize captureSize, int frameRate, CaptureCodec,
                                          double duration, bool compactWindowHevc = false);
    // captureSize is the display's native size; H.264 gets its compatible raster.
    static CaptureReadiness make(QSize displayPixelSize, std::optional<int> refreshRate,
                                 int targetFrameRate, CaptureCodec,
                                 std::optional<qint64> availableDiskBytes,
                                 bool compactWindowHevc = false);
};
} // namespace dogsc
