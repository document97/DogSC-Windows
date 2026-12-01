#pragma once
#include "core/Primitives.h"
#include "recording/RecordingRun.h"
#include <QMutex>
#include <functional>
#include <future>
#include <stdexcept>
namespace dogsc {
struct RecordingTrackFinalizationIntent {
    enum class Kind { commit, discard, rollbackFailedPreparation };
    bool operator==(const RecordingTrackFinalizationIntent &) const = default;
    Kind kind = Kind::commit;
    bool restart = false; // discard only
    static RecordingTrackFinalizationIntent commit() {
        return {};
    }
    static RecordingTrackFinalizationIntent discard(bool restart) {
        return {Kind::discard, restart};
    }
    static RecordingTrackFinalizationIntent rollbackFailedPreparation() {
        return {Kind::rollbackFailedPreparation};
    }
};
struct RecordingTrackFinalizationRequest {
    bool operator==(const RecordingTrackFinalizationRequest &) const = default;
    QUuid runId;
    quint8 startedTracks = 0;
    RecordingTrackFinalizationIntent intent;
    bool contains(RecordingStartedTrack track) const {
        return startedTracks & quint8(track);
    }
};
enum class RecordingTrackStopTarget { screen, camera, microphone };
QString recordingTrackStopTargetName(RecordingTrackStopTarget);
struct RecordingTrackStopFailure {
    bool operator==(const RecordingTrackStopFailure &) const = default;
    RecordingTrackStopTarget target;
    QString message;
    QString errorDescription() const;
};
struct RecordingPreparationRollbackError : std::runtime_error {
    QString startFailureMessage;
    QVector<RecordingTrackStopFailure> stopFailures;
    RecordingPreparationRollbackError(QString startFailure, QVector<RecordingTrackStopFailure>);
    static QString describe(const QString &startFailure, const QVector<RecordingTrackStopFailure> &);
};
struct RecordingTrackStopOutcome {
    bool operator==(const RecordingTrackStopOutcome &) const = default;
    RecordingTrackStopTarget target;
    std::optional<QString> outputPath;
    std::optional<RecordingTrackStopFailure> failure;
};
struct RecordingTrackFinalizationResult {
    RecordingTrackFinalizationRequest request;
    QVector<PointerEvent> pointerEvents;
    QVector<RecordingTrackStopOutcome> outcomes;
    QVector<RecordingTrackStopFailure> failures() const;
    std::optional<QString> outputPath(RecordingTrackStopTarget) const;
};
struct RecordingTrackFinalizerError : std::runtime_error {
    enum class Kind { staleRun, intentConflict, anotherRunFinalizing };
    Kind kind;
    explicit RecordingTrackFinalizerError(Kind);
};
// Stop operations block and throw std::exception on failure. They run on
// worker threads; screen/device, camera and microphone stop in parallel.
struct RecordingTrackFinalizerOperations {
    std::function<QVector<PointerEvent>(const QUuid &)> freezePointer;
    std::function<std::optional<QString>(const QUuid &)> stopScreen;
    std::function<void(const QUuid &)> stopCamera, stopMicrophone;
};
// One finalization per run: repeated calls with the same intent share the
// result; a different intent or another run is refused while it is active.
class RecordingTrackFinalizer {
  public:
    explicit RecordingTrackFinalizer(RecordingTrackFinalizerOperations);
    RecordingTrackFinalizationResult finalize(const RecordingTrackFinalizationRequest &,
                                              const std::optional<QUuid> &currentRunId);

  private:
    struct Finalization {
        RecordingTrackFinalizationRequest request;
        std::shared_future<RecordingTrackFinalizationResult> result;
    };
    RecordingTrackFinalizationResult perform(const RecordingTrackFinalizationRequest &,
                                             QVector<PointerEvent> frozenPointerEvents) const;
    RecordingTrackFinalizerOperations m_operations;
    QMutex m_mutex;
    std::optional<Finalization> m_active, m_completed;
};
} // namespace dogsc
