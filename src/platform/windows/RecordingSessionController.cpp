#include "RecordingSessionController.h"
#include <QFile>
#include "core/AutoZoomPlanner.h"
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <chrono>
#include <thread>
#include <windows.h>
namespace dogsc {
namespace {
double qpcSeconds() {
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return double(counter.QuadPart) / double(frequency.QuadPart);
}
bool isNonemptyFile(const QString &path) {
    const QFileInfo info(path);
    return info.isFile() && info.size() > 0;
}
QString describe(const std::exception_ptr &error) {
    try {
        std::rethrow_exception(error);
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    } catch (...) {
        return QStringLiteral("未知错误");
    }
}
} // namespace

RecordingSessionController::RecordingSessionController(WindowsScreenRecorder &screen,
                                                       WindowsCameraRecorder &camera,
                                                       WindowsMicrophoneRecorder &microphone,
                                                       PointerEventRecorder &pointer)
    : m_screen(screen), m_camera(camera), m_microphone(microphone), m_pointer(pointer),
      m_finalizer({
          [this](const QUuid &) { return m_pointer.stop(); },
          [this](const QUuid &runId) -> std::optional<QString> {
              auto stopped = m_screen.stop(runId);
              const auto path = stopped.outputPath;
              if (m_active) m_active->screenStop = std::move(stopped);
              return path;
          },
          [this](const QUuid &) { m_camera.stop(); },
          [this](const QUuid &) { m_microphone.stop(); },
      }) {}

RecordingSession RecordingSessionController::keepCompleted(const RecorderProject &project,
                                                           const RecordingSession &session,
                                                           const QString &savedFolder) {
    QDir().mkpath(savedFolder);
    return ProjectStore::moveSession(
        session, ProjectStore::automaticSaveDestination(savedFolder, project, session));
}

std::optional<QUuid> RecordingSessionController::activeRunId() const {
    return m_active ? std::optional(m_active->run.id) : std::nullopt;
}

RecordingRecoverySnapshot RecordingSessionController::snapshot(const QString &state) const {
    const auto &active = *m_active;
    RecordingRecoverySnapshot result{state, active.session,
                                     active.run.plan.configuration.captureFrameRate};
    result.performanceMonitor = active.monitor.get();
    result.appendsPerformanceSample = true;
    result.screenRelativePath = active.run.plan.primaryRecordingRelativePath();
    return result;
}

RecordingSessionController::Started
RecordingSessionController::start(const RecordingPlan &plan, const QString &workingFolder,
                                  RecorderProject project, UnexpectedStop onUnexpectedStop) {
    if (m_active) throw ScreenRecorderError(ScreenRecorderError::Kind::alreadyActive);
    const auto &configuration = plan.configuration;
    if (configuration.source == CaptureSource::device)
        throw ScreenRecorderError(ScreenRecorderError::Kind::unsupportedSource); // iOS device recording is not offered on Windows
    m_paused = false;
    {
        QMutexLocker lock(&m_warningMutex);
        m_interruptions.clear();
    }
    auto run = m_runs.begin(plan);
    const QUuid runId = run.id;
    m_camera.setUnexpectedStop([this, runId, onUnexpectedStop](const QString &message) {
        if (m_runs.isCurrent(runId) && onUnexpectedStop) onUnexpectedStop(runId, message);
    });
    m_microphone.setUnexpectedStop([this, runId](const QString &message) {
        if (!m_runs.isCurrent(runId)) return;
        const QString notice = QStringLiteral("麦克风连接已中断：%1").arg(message);
        {
            QMutexLocker lock(&m_warningMutex);
            m_interruptions << notice;
        }
        if (onMicrophoneInterruption) onMicrophoneInterruption(notice);
    });

    auto stage = [this](RecorderTransitionStage value) {
        if (onStage) onStage(value);
    };
    stage(RecorderTransitionStage::creatingProject);
    const QDateTime createdAt = QDateTime::currentDateTimeUtc();
    project.createdAt = createdAt;
    project.recordingMarkers.clear();
    project.capture = configuration;
    project.media = plan.initialMediaManifest();
    const auto session = ProjectStore::createSession(workingFolder, project.title, createdAt);
    m_active = Active{run, session, project,
                      std::make_unique<RecordingPerformanceMonitor>(session.packagePath), {}};
    auto discardSession = [&] {
        m_active.reset();
        m_runs.end(runId);
        for (int attempt = 0; attempt < 6; ++attempt) {
            if (!QFileInfo::exists(session.packagePath) || QDir(session.packagePath).removeRecursively())
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(40 * (attempt + 1)));
        }
    };
    const bool cameraOnly = configuration.source == CaptureSource::cameraOnly;
    std::optional<PointerRecordingStart> pointerStart;
    try {
        ProjectStore::saveProject(project, session);
        m_journal.persist(snapshot(QStringLiteral("recording")));
        if (!cameraOnly) {
            // Pointer first so no early click is lost, then microphone, then screen.
            const auto frame = configuration.source == CaptureSource::window
                                   ? PointerEventRecorder::trackedWindow(
                                         quintptr(configuration.windowId.value_or(0)))
                                   : PointerEventRecorder::fixed(
                                         {plan.pointerCaptureFrame.x(), plan.pointerCaptureFrame.y(),
                                          plan.pointerCaptureFrame.width(),
                                          plan.pointerCaptureFrame.height()});
            const quintptr targetWindowHandle =
                configuration.source == CaptureSource::window
                    ? quintptr(configuration.windowId.value_or(0))
                    : 0;
            pointerStart = m_pointer.start(frame, configuration.recordsKeyboardHints,
                                           targetWindowHandle);
            if (pointerStart) m_runs.markStarted(RecordingStartedTrack::pointer, runId);
        }
    } catch (...) {
        if (m_runs.active() && m_runs.active()->hasStarted(RecordingStartedTrack::pointer))
            m_pointer.stop();
        discardSession();
        throw;
    }
    ScreenRecordingStart screen;
    try {
        if (cameraOnly) {
            if (configuration.recordsMicrophone) {
                stage(RecorderTransitionStage::startingMicrophone);
                m_runs.markStarted(RecordingStartedTrack::microphone, runId);
                m_microphone.start(session.microphoneRecordingPath(),
                                   configuration.microphoneDeviceId.value_or(QString()));
            }
            stage(RecorderTransitionStage::startingCamera);
            m_camera.start(session.recordingPath(plan.primaryRecordingRelativePath()),
                           configuration.cameraDeviceId.value_or(QString()),
                           configuration.cameraCaptureResolution);
            m_runs.markStarted(RecordingStartedTrack::camera, runId);
            screen.firstFrameHostTime = m_camera.firstFrameHostTime().value_or(qpcSeconds());
            screen.firstFrameWallTime = m_camera.recordingStartedAt().value_or(0.0);
        } else {
            if (configuration.recordsCamera) {
                stage(RecorderTransitionStage::startingCamera);
                m_camera.start(session.cameraRecordingPath(),
                               configuration.cameraDeviceId.value_or(QString()),
                               configuration.cameraCaptureResolution);
                m_runs.markStarted(RecordingStartedTrack::camera, runId);
            }
            if (configuration.recordsMicrophone) {
                stage(RecorderTransitionStage::startingMicrophone);
                m_runs.markStarted(RecordingStartedTrack::microphone, runId);
                m_microphone.start(session.microphoneRecordingPath(),
                                   configuration.microphoneDeviceId.value_or(QString()));
            }
            stage(RecorderTransitionStage::startingPrimaryCapture);
            screen = m_screen.start(*m_runs.active(),
                                    session.recordingPath(plan.primaryRecordingRelativePath()),
                                    onUnexpectedStop);
            m_runs.markStarted(RecordingStartedTrack::screen, runId);
        }

        stage(RecorderTransitionStage::aligningTimeline);
        // Align every track on the host clock of the first written primary frame.
        auto &media = *m_active->project.media;
        auto align = [&](std::optional<MediaReference> &reference, std::optional<double> source,
                         std::optional<double> startedAt) {
            if (!reference) return;
            if (source) {
                reference->startOffset = 0;
                reference->sourceStartTime = *source;
            } else if (startedAt) {
                const double delta = *startedAt - screen.firstFrameWallTime;
                reference->startOffset = std::max(delta, 0.0);
                reference->sourceStartTime = std::max(-delta, 0.0);
            }
        };
        if (!cameraOnly)
            align(media.camera, m_camera.recordedSourceTime(screen.firstFrameHostTime),
                  m_camera.recordingStartedAt());
        align(media.microphone, m_microphone.recordedSourceTime(screen.firstFrameHostTime),
              m_microphone.recordingStartedAt());
        if (media.pointerEvents) {
            const double delta = pointerStart
                                     ? double(pointerStart->hostTime100ns) / 1e7 - screen.firstFrameHostTime
                                     : 0;
            media.pointerEvents->startOffset = std::max(delta, 0.0);
            media.pointerEvents->sourceStartTime = std::max(-delta, 0.0);
        }
        ProjectStore::saveProject(m_active->project, session);
    } catch (...) {
        const auto startError = std::current_exception();
        const auto tracks = m_runs.active() ? m_runs.active()->startedTracks : quint8(0);
        RecordingTrackFinalizationRequest rollback{runId, quint8(tracks),
                                                   RecordingTrackFinalizationIntent::rollbackFailedPreparation()};
        const auto result = m_finalizer.finalize(rollback, runId);
        discardSession();
        if (result.failures().isEmpty()) std::rethrow_exception(startError);
        throw RecordingPreparationRollbackError(describe(startError), result.failures());
    }
    return {*m_runs.active(), session, m_active->project, screen.firstFrameWallTime};
}

void RecordingSessionController::setPaused(bool paused) {
    if (!m_active || m_paused == paused) return;
    const bool cameraOnly = m_active->run.plan.configuration.source == CaptureSource::cameraOnly;
    if (!cameraOnly)
        m_screen.setPaused(m_active->run.id, paused);
    if (m_active->run.plan.configuration.recordsCamera) {
        if (paused)
            m_camera.pause();
        else
            m_camera.resume();
    }
    if (m_active->run.plan.configuration.recordsMicrophone) {
        if (paused)
            m_microphone.pause();
        else
            m_microphone.resume();
    }
    if (!cameraOnly) {
        if (paused)
            m_pointer.pause();
        else
            m_pointer.resume();
    }
    m_paused = paused;
    try {
        m_journal.persist(snapshot(paused ? QStringLiteral("paused") : QStringLiteral("recording")));
    } catch (const std::exception &) {
        // The next heartbeat retries; recording continues.
    }
}

void RecordingSessionController::setSurfaceVisibility(const QUuid &runId, bool hidesDesktopFiles,
                                                      bool hidesDock) {
    m_screen.setSurfaceVisibility(runId, hidesDesktopFiles, hidesDock);
}

void RecordingSessionController::heartbeat() {
    if (!m_active) return;
    const bool cameraOnly = m_active->run.plan.configuration.source == CaptureSource::cameraOnly;
    auto current = snapshot(m_paused ? QStringLiteral("paused") : QStringLiteral("recording"));
    if (!cameraOnly) {
        current.measurement = m_screen.currentMeasurement();
        if (const auto audio = m_screen.currentAudioDiagnostics())
            current.systemAudioDiagnostics = audio->encode();
    }
    if (const auto microphone = m_microphone.captureDiagnostics())
        current.microphoneDiagnostics = microphone->encode();
    if (m_active->run.plan.configuration.recordsCamera)
        if (const auto camera = m_camera.captureDiagnostics())
            current.cameraDiagnostics = camera->encode();
    m_journal.persist(current);
}

QStringList RecordingSessionController::discard(bool restart) {
    if (!m_active) throw ScreenRecorderError(ScreenRecorderError::Kind::runNotActive);
    const auto run = *m_runs.active();
    if (onStage) onStage(RecorderTransitionStage::discardingRecording);
    m_paused = false;
    const auto result = m_finalizer.finalize(
        {run.id, run.startedTracks, RecordingTrackFinalizationIntent::discard(restart)}, run.id);
    QStringList problems;
    for (const auto &failure : result.failures()) problems << failure.errorDescription();
    try {
        m_journal.persist(snapshot(QStringLiteral("discarded")));
    } catch (const std::exception &) {
        // The package is about to be removed; a stale manifest goes with it.
    }
    const QString package = m_active->session.packagePath;
    m_runs.end(run.id);
    m_active.reset();
    bool removed = false;
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (!QFileInfo::exists(package) || QFile::moveToTrash(package)) {
            removed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40 * (attempt + 1)));
    }
    if (!removed && !QDir(package).removeRecursively())
        problems << QStringLiteral("无法将录制移到回收站或删除临时录制目录。");
    return problems;
}

std::optional<double> RecordingSessionController::currentSourceTime() const {
    if (!m_active)
        return std::nullopt;
    if (m_active->run.plan.configuration.source == CaptureSource::cameraOnly)
        return m_camera.recordedSourceTime(qpcSeconds());
    return m_screen.recordedSourceTime(qpcSeconds());
}

RecordingSessionController::Finished
RecordingSessionController::stop(const QVector<RecordingMarker> &markers) {
    if (!m_active) throw ScreenRecorderError(ScreenRecorderError::Kind::runNotActive);
    const auto run = *m_runs.active();
    const auto &configuration = run.plan.configuration;
    const bool cameraOnly = configuration.source == CaptureSource::cameraOnly;
    // One shared stop instant bounds every auxiliary track.
    const double stopHostTime = qpcSeconds();
    auto &project = m_active->project;
    if (!cameraOnly && project.media && project.media->camera)
        if (const auto end = m_camera.recordedSourceTime(stopHostTime))
            project.media->camera->sourceEndTime = *end;
    if (project.media && project.media->microphone)
        if (const auto end = m_microphone.recordedSourceTime(stopHostTime))
            project.media->microphone->sourceEndTime = *end;
    m_paused = false;
    project.recordingMarkers = markers;
    if (onStage) onStage(RecorderTransitionStage::finalizingTracks);

    const auto result = m_finalizer.finalize(
        {run.id, run.startedTracks, RecordingTrackFinalizationIntent::commit()}, run.id);
    Finished finished{m_active->session, project, {}, {}, {}};
    for (const auto &failure : result.failures()) finished.warnings << failure.errorDescription();
    {
        QMutexLocker lock(&m_warningMutex);
        finished.warnings << m_interruptions;
    }
    auto recordingPath = cameraOnly ? std::optional<QString>()
                                    : result.outputPath(RecordingTrackStopTarget::screen);
    const QString candidate = m_active->session.recordingPath(run.plan.primaryRecordingRelativePath());
    if (!recordingPath && isNonemptyFile(candidate)) recordingPath = candidate;
    const bool usable = recordingPath && QFileInfo(*recordingPath).size() > 1024;

    if (onStage) onStage(RecorderTransitionStage::validatingRecording);
    auto &media = *finished.project.media;
    finished.project.capture = configuration;
    const auto measurement =
        (!cameraOnly && m_active->screenStop) ? m_active->screenStop->measurement : std::nullopt;
    if (!cameraOnly) {
        const auto pointerReference = media.pointerEvents.value_or(MediaReference{});
        const auto pointer = finalizeRecordingPointer(
            result.pointerEvents, pointerReference.startOffset, pointerReference.sourceStartTime,
            run.plan.automaticallyCreatesZooms, finished.project.motion.defaultZoomEasing,
            finished.project.motion.defaultZoomTransitionDuration);
        finished.pointerEvents = pointer.events;
        if (media.pointerEvents) {
            media.pointerEvents->startOffset = 0;
            media.pointerEvents->sourceStartTime = 0;
        }
        // Clip to the active capture duration (the original clips to the file duration).
        finished.project.timeline.zoomClips =
            measurement ? AutoZoomPlanner::clipped(pointer.automaticZoomAnimations, measurement->elapsed)
                        : pointer.automaticZoomAnimations;
        if (!media.camera || !isNonemptyFile(m_active->session.cameraRecordingPath()))
            media.camera.reset();
    } else {
        finished.pointerEvents.clear();
        finished.project.timeline.zoomClips.clear();
        media.camera.reset();
        media.pointerEvents.reset();
    }
    if (!isNonemptyFile(m_active->session.microphoneRecordingPath())) media.microphone.reset();
    if (!usable) finished.project.media.reset();
    finished.recordingPath = usable ? recordingPath : std::nullopt;

    const auto cleanup = qScopeGuard([&] {
        m_runs.end(run.id);
        m_active.reset();
    });
    if (onStage) onStage(RecorderTransitionStage::savingProject);
    if (!cameraOnly)
        ProjectStore::savePointerEvents(finished.pointerEvents, m_active->session);
    ProjectStore::saveProject(finished.project, m_active->session);
    if (usable) {
        auto complete = snapshot(QStringLiteral("complete"));
        complete.measurement = measurement;
        if (m_active->screenStop && m_active->screenStop->systemAudio)
            complete.systemAudioDiagnostics = m_active->screenStop->systemAudio->encode();
        if (configuration.recordsMicrophone)
            if (const auto microphone = m_microphone.captureDiagnostics())
                complete.microphoneDiagnostics = microphone->encode();
        if (configuration.recordsCamera)
            if (const auto camera = m_camera.captureDiagnostics())
                complete.cameraDiagnostics = camera->encode();
        m_journal.persist(complete);
    }
    return finished;
}
} // namespace dogsc
