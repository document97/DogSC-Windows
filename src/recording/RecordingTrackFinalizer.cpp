#include "recording/RecordingTrackFinalizer.h"
namespace dogsc {
QString recordingTrackStopTargetName(RecordingTrackStopTarget target) {
    switch (target) {
    case RecordingTrackStopTarget::screen:
        return QStringLiteral("屏幕");
    case RecordingTrackStopTarget::camera:
        return QStringLiteral("摄像头");
    case RecordingTrackStopTarget::microphone:
        return QStringLiteral("麦克风");
    }
    return {};
}

QString RecordingTrackStopFailure::errorDescription() const {
    return QStringLiteral("%1轨道停止失败：%2").arg(recordingTrackStopTargetName(target), message);
}

QString RecordingPreparationRollbackError::describe(
    const QString &startFailure, const QVector<RecordingTrackStopFailure> &stopFailures) {
    QStringList cleanup;
    for (const auto &failure : stopFailures) cleanup << failure.errorDescription();
    return cleanup.isEmpty()
               ? startFailure
               : startFailure + QStringLiteral("；") + cleanup.join(QStringLiteral("；"));
}

RecordingPreparationRollbackError::RecordingPreparationRollbackError(
    QString startFailure, QVector<RecordingTrackStopFailure> failures)
    : std::runtime_error(describe(startFailure, failures).toStdString()),
      startFailureMessage(std::move(startFailure)), stopFailures(std::move(failures)) {}

QVector<RecordingTrackStopFailure> RecordingTrackFinalizationResult::failures() const {
    QVector<RecordingTrackStopFailure> result;
    for (const auto &outcome : outcomes)
        if (outcome.failure) result << *outcome.failure;
    return result;
}

std::optional<QString>
RecordingTrackFinalizationResult::outputPath(RecordingTrackStopTarget target) const {
    for (const auto &outcome : outcomes)
        if (outcome.target == target) return outcome.outputPath;
    return std::nullopt;
}

namespace {
QString finalizerMessage(RecordingTrackFinalizerError::Kind kind) {
    switch (kind) {
    case RecordingTrackFinalizerError::Kind::staleRun:
        return QStringLiteral("这次录制已结束或已被替换，不能再停止它的轨道。");
    case RecordingTrackFinalizerError::Kind::intentConflict:
        return QStringLiteral("这次录制已经按另一种方式结束，不能在写入过程中改变结束意图。");
    case RecordingTrackFinalizerError::Kind::anotherRunFinalizing:
        return QStringLiteral("另一次录制仍在结束写入，不能同时停止新的录制。");
    }
    return {};
}

RecordingTrackStopOutcome stop(RecordingTrackStopTarget target,
                               const std::function<std::optional<QString>()> &operation) {
    try {
        return {target, operation(), std::nullopt};
    } catch (const std::exception &error) {
        return {target, std::nullopt,
                RecordingTrackStopFailure{target, QString::fromUtf8(error.what())}};
    } catch (...) {
        return {target, std::nullopt,
                RecordingTrackStopFailure{target, QStringLiteral("未知错误")}};
    }
}
} // namespace

RecordingTrackFinalizerError::RecordingTrackFinalizerError(Kind kind)
    : std::runtime_error(finalizerMessage(kind).toStdString()), kind(kind) {}

RecordingTrackFinalizer::RecordingTrackFinalizer(RecordingTrackFinalizerOperations operations)
    : m_operations(std::move(operations)) {}

RecordingTrackFinalizationResult
RecordingTrackFinalizer::finalize(const RecordingTrackFinalizationRequest &request,
                                  const std::optional<QUuid> &currentRunId) {
    using K = RecordingTrackFinalizerError::Kind;
    std::shared_future<RecordingTrackFinalizationResult> pending;
    {
        QMutexLocker lock(&m_mutex);
        if (m_completed && m_completed->request.runId == request.runId) {
            if (m_completed->request.intent != request.intent)
                throw RecordingTrackFinalizerError(K::intentConflict);
            return m_completed->result.get();
        }
        if (m_active) {
            if (m_active->request.runId != request.runId)
                throw RecordingTrackFinalizerError(K::anotherRunFinalizing);
            if (m_active->request.intent != request.intent)
                throw RecordingTrackFinalizerError(K::intentConflict);
            pending = m_active->result;
        } else {
            if (currentRunId != request.runId) throw RecordingTrackFinalizerError(K::staleRun);
            // The pointer stream freezes before any writer stops.
            auto frozen = request.contains(RecordingStartedTrack::pointer)
                              ? m_operations.freezePointer(request.runId)
                              : QVector<PointerEvent>{};
            pending = std::async(std::launch::async, [this, request, frozen] {
                          return perform(request, frozen);
                      }).share();
            m_active = Finalization{request, pending};
        }
    }
    auto result = pending.get();
    QMutexLocker lock(&m_mutex);
    if (m_active && m_active->request == request) {
        m_completed = m_active;
        m_active.reset();
    }
    return result;
}

RecordingTrackFinalizationResult
RecordingTrackFinalizer::perform(const RecordingTrackFinalizationRequest &request,
                                 QVector<PointerEvent> frozenPointerEvents) const {
    const auto &ops = m_operations;
    const QUuid id = request.runId;
    using Outcome = std::optional<RecordingTrackStopOutcome>;
    auto primary = std::async(std::launch::async, [&]() -> Outcome {
        if (request.contains(RecordingStartedTrack::screen))
            return stop(RecordingTrackStopTarget::screen, [&] { return ops.stopScreen(id); });
        return std::nullopt;
    });
    auto auxiliary = [&](RecordingTrackStopTarget target, RecordingStartedTrack track,
                         const std::function<void(const QUuid &)> &operation) {
        return std::async(std::launch::async, [&, target, track]() -> Outcome {
            if (!request.contains(track)) return std::nullopt;
            return stop(target, [&] {
                operation(id);
                return std::optional<QString>();
            });
        });
    };
    auto camera = auxiliary(RecordingTrackStopTarget::camera, RecordingStartedTrack::camera,
                            ops.stopCamera);
    auto microphone = auxiliary(RecordingTrackStopTarget::microphone,
                                RecordingStartedTrack::microphone, ops.stopMicrophone);
    RecordingTrackFinalizationResult result{request, std::move(frozenPointerEvents), {}};
    for (auto *future : {&primary, &camera, &microphone})
        if (auto outcome = future->get()) result.outcomes << *outcome;
    return result;
}
} // namespace dogsc
