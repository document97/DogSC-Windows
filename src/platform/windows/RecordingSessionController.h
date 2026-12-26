#pragma once
#include "PointerEventRecorder.h"
#include "WindowsCameraRecorder.h"
#include "WindowsMicrophoneRecorder.h"
#include "WindowsScreenRecorder.h"
#include "recording/RecordingDiagnostics.h"
#include "recording/RecordingTrackFinalizer.h"
namespace dogsc {
// The non-UI recording lifecycle of AppModel.startRecording / stopRecording /
// toggleRecordingPause: session creation, track start order and rollback,
// host-clock timeline alignment, recovery journal, finalization and saving.
// Calls block; the shell runs them on a worker thread.
class RecordingSessionController {
  public:
    struct Started {
        RecordingRun run;
        RecordingSession session;
        RecorderProject project;
        double startedAt = 0; // wall seconds of the first screen frame
    };
    struct Finished {
        RecordingSession session;
        RecorderProject project;
        QVector<PointerEvent> pointerEvents;
        std::optional<QString> recordingPath; // nullopt when the screen file is unusable
        QStringList warnings;
    };
    using Warning = std::function<void(const QString &)>;
    using UnexpectedStop = std::function<void(const QUuid &runId, const QString &message)>;
    // Called from the calling (worker) thread as start and stop advance.
    std::function<void(RecorderTransitionStage)> onStage;
    // Called from the worker/audio thread when the microphone disconnects mid-recording.
    std::function<void(const QString &)> onMicrophoneInterruption;
    RecordingSessionController(WindowsScreenRecorder &, WindowsCameraRecorder &,
                               WindowsMicrophoneRecorder &,
                               PointerEventRecorder &);
    // Throws the start failure (or RecordingPreparationRollbackError).
    Started start(const RecordingPlan &, const QString &workingFolder, RecorderProject project,
                  UnexpectedStop onUnexpectedStop = {});
    void setPaused(bool paused);
    void setSurfaceVisibility(const QUuid &runId, bool hidesDesktopFiles, bool hidesDock);
    bool isPaused() const {
        return m_paused;
    }
    // Every 2 s while recording: recovery manifest plus a performance sample.
    void heartbeat();
    // Markers taken during the run are written into the finished project.
    Finished stop(const QVector<RecordingMarker> &markers = {});
    // Ends the run without keeping it: tracks are discarded and the package
    // goes to the recycle bin. Returns the problems met on the way.
    QStringList discard(bool restart);
    std::optional<FrameRateMeasurement> liveMeasurement() const {
        return m_active ? m_screen.currentMeasurement() : std::nullopt;
    }
    // Source time of the screen track now; nullopt while nothing is written.
    std::optional<double> currentSourceTime() const;
    // Keeping an unsaved completed take moves the working package into the
    // saved-projects folder under a unique title-based name.
    static RecordingSession keepCompleted(const RecorderProject &, const RecordingSession &,
                                          const QString &savedFolder);
    std::optional<QUuid> activeRunId() const;

  private:
    struct Active {
        RecordingRun run;
        RecordingSession session;
        RecorderProject project;
        std::unique_ptr<RecordingPerformanceMonitor> monitor;
        std::optional<ScreenRecordingStop> screenStop;
    };
    RecordingRecoverySnapshot snapshot(const QString &state) const;
    WindowsScreenRecorder &m_screen;
    WindowsCameraRecorder &m_camera;
    WindowsMicrophoneRecorder &m_microphone;
    PointerEventRecorder &m_pointer;
    RecordingRunState m_runs;
    RecordingTrackFinalizer m_finalizer;
    RecordingRecoveryJournal m_journal;
    std::optional<Active> m_active;
    bool m_paused = false;
    QStringList m_interruptions;
    QMutex m_warningMutex;
};
} // namespace dogsc
