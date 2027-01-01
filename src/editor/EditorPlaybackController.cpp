#include "EditorPlaybackController.h"
#include <QtConcurrent>
#include <chrono>
#include <cmath>
namespace dogsc {
namespace {
std::optional<MediaReference> manifestCamera(const EditorPreparedMedia &media) {
    const auto &manifest = media.request.mediaManifest;
    return manifest ? manifest->camera : std::nullopt;
}
} // namespace

double EditorPlaybackClockPolicy::clampedTime(double time, double duration) {
    if (!std::isfinite(time))
        return 0;
    return std::min(std::max(time, 0.0), std::max(duration, 0.0));
}

double EditorPlaybackClockPolicy::resolvedTime(double playerTime, double anchorTime,
                                               double anchorUptime, double uptime, float rate,
                                               bool transportIsAdvancing, double duration) {
    // The master clock is a continuous item timebase; predicting a second
    // display clock let video run ahead of audio (perceived lip-sync drift).
    if (std::isfinite(playerTime) && playerTime >= 0)
        return clampedTime(playerTime, duration);
    // Monotonic fallback only while the transport cannot vend a numeric time.
    const double safeRate = rate > 0 && transportIsAdvancing ? double(rate) : 0;
    return clampedTime(anchorTime + std::max(uptime - anchorUptime, 0.0) * safeRate, duration);
}

EditorCameraSyncAction EditorCameraSyncPolicy::action(double outputTime, bool isAvailable,
                                                      double cameraTime, float masterRate,
                                                      float cameraRate, double cameraFrameRate,
                                                      bool hasPendingSeek, bool force) {
    using K = EditorCameraSyncAction::Kind;
    if (!isAvailable)
        return {K::pauseAndHide};
    if (hasPendingSeek && !force)
        return {K::waitForPendingSeek};
    // A healthy 25 FPS camera holds frames for 40 ms; a 16.7 ms threshold read
    // ordinary holds as drift and froze the speaker with exact seeks.
    const double safeFrameRate = std::max(cameraFrameRate, 1.0);
    const double tolerance = std::max(1.5 / safeFrameRate, 0.040);
    if (force || !std::isfinite(cameraTime) || std::abs(cameraTime - outputTime) > tolerance)
        return {K::seek, outputTime, tolerance / 2};
    if (masterRate == 0)
        return cameraRate == 0 ? EditorCameraSyncAction{K::none}
                               : EditorCameraSyncAction{K::matchRate, 0, 0, 0};
    return cameraRate == masterRate ? EditorCameraSyncAction{K::none}
                                    : EditorCameraSyncAction{K::matchRate, 0, 0, masterRate};
}

double editorPlaybackUptime() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

EditorPlaybackController::EditorPlaybackController(TransportFactory factory,
                                                   PausedFrameDecoder pausedFrames,
                                                   std::function<double()> uptime,
                                                   QObject *parent)
    : QObject(parent), m_transportFactory(std::move(factory)),
      m_pausedFrameDecoder(std::move(pausedFrames)),
      m_uptime(uptime ? std::move(uptime) : editorPlaybackUptime) {
    m_auditionTimer.setInterval(40);
}

EditorPlaybackController::~EditorPlaybackController() {
    cancelPausedFrameDecode();
    removeObservers();
    if (m_primaryPlayer)
        m_primaryPlayer->pause();
    if (m_cameraPlayer)
        m_cameraPlayer->pause();
}

bool EditorPlaybackController::canPlay() const {
    return m_lifecycle.kind == EditorPlaybackLifecycle::Kind::ready && m_primaryPlayer &&
           m_duration > 0;
}

EditorPlaybackTimelineSnapshot EditorPlaybackController::timelineSnapshot() const {
    return {m_latestOutputTime, m_duration, m_isPlaying, m_allowsViewportReveal};
}

void EditorPlaybackController::setLifecycle(EditorPlaybackLifecycle lifecycle) {
    m_lifecycle = std::move(lifecycle);
    emit stateChanged();
    handleAuditionLifecycleChange();
}

void EditorPlaybackController::setPlaying(bool playing) {
    if (m_isPlaying == playing)
        return;
    m_isPlaying = playing;
    notifyTimeline();
    emit stateChanged();
}

void EditorPlaybackController::setDuration(double duration) {
    if (m_duration == duration)
        return;
    m_duration = duration;
    notifyTimeline();
    emit stateChanged();
}

void EditorPlaybackController::setLatestOutputTime(double time) {
    const double previous = m_latestOutputTime;
    m_latestOutputTime = time;
    if (std::abs(previous - time) <= 0.000001)
        return;
    if (m_defersTimelineNotification)
        m_timelineNotificationIsPending = true;
    else
        notifyTimeline();
}

void EditorPlaybackController::setCameraTimingRevision(quint64 revision) {
    m_cameraTimingRevision = revision;
    emit stateChanged();
    startPendingAuditionIfReady();
}

void EditorPlaybackController::notifyTimeline() {
    emit timelineChanged(timelineSnapshot());
}

// The display refresh gives visual composition first use of the sampled
// clock; timeline layers consume the same snapshot right after.
void EditorPlaybackController::flushDeferredTimelineNotification() {
    if (!m_timelineNotificationIsPending)
        return;
    m_timelineNotificationIsPending = false;
    notifyTimeline();
}

void EditorPlaybackController::install(const std::optional<EditorPreparedMedia> &prepared,
                                       const AudioStyle &audio,
                                       const QMap<QString, PrimarySegmentAudioOverrides> &overrides,
                                       int frameRate, std::optional<double> initialTime,
                                       quint64 cameraTimingRevision) {
    const quint64 requestedInstall = ++m_installToken;
    if (!prepared) {
        teardownTransport(false);
        setLifecycle({EditorPlaybackLifecycle::Kind::preparing});
        return;
    }
    QPointer<EditorPlaybackController> self(this);
    if (m_endpoints && m_endpoints->generation == prepared->generation && m_preparedMedia &&
        m_preparedMedia->generation == prepared->generation) {
        const auto media = *prepared;
        auto finish = [self, media, frameRate, requestedInstall, cameraTimingRevision, audio,
                       overrides] {
            if (!self)
                return;
            self->m_frameRate = std::max(frameRate, 1);
            self->m_cameraFrameRate = cameraFrameRateOf(media);
            if (self->m_installToken != requestedInstall)
                return;
            self->setCameraTimingRevision(cameraTimingRevision);
            self->updateAudio(audio, overrides);
        };
        if (m_preparedMedia->plan().camera != prepared->plan().camera ||
            manifestCamera(*m_preparedMedia) != manifestCamera(*prepared)) {
            installCameraTimingUpdate(*prepared, requestedInstall, finish);
        } else {
            m_preparedMedia = prepared;
            finish();
        }
        return;
    }

    // PRE-008: hold the last valid generation while the replacement items
    // seek; clearing endpoints exposed a black fallback on every split.
    if (m_primaryPlayer && m_endpoints) {
        ++m_playbackStartToken;
        ++m_seekToken;
        ++m_cameraSeekToken;
        m_cameraSeekIsPending = false;
        cancelScrubScheduling();
        m_scrubIsActive = false;
        cancelPausedFrameDecode();
        const double heldTime = EditorPlaybackClockPolicy::clampedTime(
            m_isPlaying ? m_primaryPlayer->currentTime() : m_latestOutputTime, m_duration);
        m_primaryPlayer->pause();
        if (m_cameraPlayer)
            m_cameraPlayer->pause();
        m_primaryPlayer->cancelPendingSeeks();
        if (m_cameraPlayer)
            m_cameraPlayer->cancelPendingSeeks();
        setPlaying(false);
        setLatestOutputTime(heldTime);
        resetPlaybackAnchor(heldTime);
    } else {
        teardownTransport(false);
    }
    setLifecycle({EditorPlaybackLifecycle::Kind::preparing});
    const auto media = *prepared;
    const auto screen = m_transportFactory(media, EditorPlaybackRole::screen, false);
    if (!screen || !screen->transport) {
        const QString message = "预览播放失败";
        m_errorMessage = message;
        setLifecycle(EditorPlaybackLifecycle::failed(message));
        return;
    }
    screen->transport->setAudio(audio, overrides);
    const auto camera = media.plan().camera
                            ? m_transportFactory(media, EditorPlaybackRole::camera, true)
                            : std::nullopt;
    const auto cameraTransport = camera ? camera->transport : nullptr;
    const auto cameraOutput = camera ? camera->output : nullptr;
    struct InitialFrames {
        std::optional<QImage> screen, camera;
        int remaining = 0;
    };
    struct InstallAttempt {
        std::optional<double> pendingInitialTime;
        std::function<void()> run;
    };
    auto attempt = std::make_shared<InstallAttempt>();
    attempt->pendingInitialTime = initialTime;

    attempt->run = [self, media, screen = *screen, cameraTransport, cameraOutput, frameRate,
                    requestedInstall, cameraTimingRevision, attempt] {
        if (!self)
            return;
        auto &ctrl = *self;
        if (ctrl.m_installToken != requestedInstall) {
            screen.transport->pause();
            if (cameraTransport)
                cameraTransport->pause();
            return;
        }
        const quint64 requestedSeek = ctrl.m_seekToken;
        const double requestedOutputTime = ctrl.m_latestOutputTime;
        const double safeTime = EditorPlaybackClockPolicy::clampedTime(
            attempt->pendingInitialTime.value_or(requestedOutputTime), media.outputDuration());
        attempt->pendingInitialTime.reset();
        const bool cameraCoversStart = media.plan().camera && media.plan().camera->contains(safeTime);

        auto finishInstall = [self, media, screen, cameraTransport, cameraOutput, safeTime,
                              frameRate, requestedInstall, cameraTimingRevision, cameraCoversStart,
                              requestedSeek, requestedOutputTime, attempt](const InitialFrames &frames) {
            if (!self) {
                attempt->run = {};
                return;
            }
            auto &c = *self;
            if (c.m_installToken != requestedInstall) {
                attempt->run = {};
                screen.transport->pause();
                if (cameraTransport)
                    cameraTransport->pause();
                return;
            }
            // v0.1.8: Keep first-frame protection, but if a seek/Q/W changed the
            // logical playhead during this await, chase it instead of overwriting it.
            if (c.m_seekToken != requestedSeek ||
                std::abs(c.m_latestOutputTime - requestedOutputTime) > 0.000001) {
                attempt->run();
                return;
            }
            attempt->run = {};
            // A ripple rebuild may have no camera pixel yet. Bridge only within
            // the same editor and camera asset, never into an unrelated project.
            const bool canBridgeCamera =
                c.m_preparedMedia &&
                c.m_preparedMedia->request.editorSessionID == media.request.editorSessionID &&
                c.m_preparedMedia->request.camera == media.request.camera && cameraCoversStart;
            const auto cameraBridge = canBridgeCamera ? c.m_pausedCameraImage : std::nullopt;
            // Swap the complete transport generation in one turn; the old
            // endpoints stay renderable until exactly here.
            c.removeObservers();
            ++c.m_seekToken;
            ++c.m_cameraSeekToken;
            c.m_cameraSeekIsPending = false;
            c.cancelPausedFrameDecode();
            if (c.m_primaryPlayer) {
                c.m_primaryPlayer->pause();
                c.m_primaryPlayer->cancelPendingSeeks();
            }
            if (c.m_cameraPlayer) {
                c.m_cameraPlayer->pause();
                c.m_cameraPlayer->cancelPendingSeeks();
            }
            c.m_primaryPlayer = screen.transport;
            c.m_cameraPlayer = cameraTransport;
            c.m_primarySeekIsPending = false;
            c.m_preparedMedia = media;
            c.m_frameRate = std::max(frameRate, 1);
            c.m_cameraFrameRate = cameraFrameRateOf(media);
            c.setDuration(media.outputDuration());
            c.setLatestOutputTime(safeTime);
            c.m_pausedScreenImage = frames.screen;
            c.m_pausedCameraImage = frames.camera ? frames.camera : cameraBridge;
            c.m_endpoints = EditorPlaybackMediaEndpoints{media.generation, screen.output, cameraOutput};
            c.setLifecycle(EditorPlaybackLifecycle::ready(media.generation));
            c.setCameraTimingRevision(cameraTimingRevision);
            c.m_errorMessage.clear();
            c.m_lastCameraAvailability = c.cameraIsAvailable(safeTime);
            c.advanceDiscontinuity();
            c.resetPlaybackAnchor(safeTime);
            c.installObservers();
            if (c.m_deferredPlaybackIntent) {
                c.m_deferredPlaybackIntent = false;
                c.startPlaybackFromCurrentPosition();
            } else if (!frames.screen || (cameraCoversStart && !frames.camera)) {
                // v0.1.8: An exact first pair is already installed in the normal path;
                // do not immediately start two more full-composition decoders.
                c.refreshPausedFrames(safeTime);
            }
            emit c.stateChanged();
        };

        auto loadInitialFrames = [self, screen, cameraTransport, cameraOutput, safeTime,
                                  cameraCoversStart, requestedInstall, requestedSeek,
                                  requestedOutputTime, attempt, finishInstall] {
            if (!self) {
                attempt->run = {};
                return;
            }
            auto &c = *self;
            if (c.m_installToken != requestedInstall) {
                attempt->run = {};
                screen.transport->pause();
                if (cameraTransport)
                    cameraTransport->pause();
                return;
            }
            if (c.m_seekToken != requestedSeek ||
                std::abs(c.m_latestOutputTime - requestedOutputTime) > 0.000001) {
                attempt->run();
                return;
            }
            auto frames = std::make_shared<InitialFrames>();
            const bool loadsCamera = cameraOutput && cameraCoversStart;
            frames->remaining = 1 + (loadsCamera ? 1 : 0);
            auto arrived = [frames, finishInstall] {
                if (--frames->remaining == 0)
                    finishInstall(*frames);
            };
            if (screen.output)
                screen.output->requestInitialFrame(safeTime, [self, frames, arrived](auto image) {
                    if (!self)
                        return;
                    frames->screen = std::move(image);
                    arrived();
                });
            else
                arrived();
            if (loadsCamera)
                cameraOutput->requestInitialFrame(safeTime, [self, frames, arrived](auto image) {
                    if (!self)
                        return;
                    frames->camera = std::move(image);
                    arrived();
                });
        };

        screen.transport->seek(safeTime, 0, 0,
                               [self, screen, cameraTransport, cameraCoversStart, safeTime,
                                requestedInstall, attempt, loadInitialFrames](bool) {
                                   if (!self) {
                                       attempt->run = {};
                                       return;
                                   }
                                   if (self->m_installToken != requestedInstall) {
                                       attempt->run = {};
                                       screen.transport->pause();
                                       if (cameraTransport)
                                           cameraTransport->pause();
                                       return;
                                   }
                                   if (cameraTransport && cameraCoversStart)
                                       cameraTransport->seek(safeTime, 0, 0,
                                                             [self, loadInitialFrames](bool) {
                                                                 if (self)
                                                                     loadInitialFrames();
                                                             });
                                   else
                                       loadInitialFrames();
                               });
    };
    attempt->run();
}

void EditorPlaybackController::updateAudio(
    const AudioStyle &audio, const QMap<QString, PrimarySegmentAudioOverrides> &overrides) {
    if (!m_preparedMedia || !m_primaryPlayer)
        return;
    m_primaryPlayer->setAudio(audio, overrides);
}

void EditorPlaybackController::updateAudioClips(const QVector<AudioClip> &clips,
                                                const QString &packagePath) {
    if (!m_preparedMedia || !m_primaryPlayer)
        return;
    const float micGain =
        m_preparedMedia->payload ? m_preparedMedia->payload->microphoneCalibrationGain : 1.0f;
    m_primaryPlayer->setAudioClips(clips, packagePath, micGain);
}

void EditorPlaybackController::updateSpeechRanges(
    const QVector<std::pair<double, double>> &ranges) {
    if (!m_preparedMedia || !m_primaryPlayer)
        return;
    m_primaryPlayer->setSpeechRanges(ranges);
}

void EditorPlaybackController::updateInteractionSound(
    const InteractionSoundMix &mix, const QVector<InteractionSoundEvent> &events) {
    if (!m_preparedMedia || !m_primaryPlayer)
        return;
    m_primaryPlayer->setInteractionSound(mix, events);
}

// Reviews a camera timing edit only after the rebuilt camera transport is
// installed, so inspector and timeline edits share one cancellable audition.
void EditorPlaybackController::scheduleCameraSyncAudition(double requestedOutputTime) {
    cancelCameraSyncAudition();
    m_pendingAudition = AuditionRequest{
        QUuid::createUuid(), EditorPlaybackClockPolicy::clampedTime(requestedOutputTime, m_duration),
        m_cameraTimingRevision};
    pause();
    startPendingAuditionIfReady();
}

void EditorPlaybackController::cancelCameraSyncAudition() {
    const bool wasActive = cameraSyncAuditionIsActive();
    m_pendingAudition.reset();
    m_activeAuditionID = QUuid();
    m_auditionTimer.stop();
    m_auditionTimer.disconnect(this);
    if (!wasActive)
        return;
    if (m_isPlaying) {
        pause();
    } else {
        // An exact seek can still be pending before playback flips to true;
        // its resume callback must not start an audition after closing.
        ++m_playbackStartToken;
        ++m_seekToken;
        ++m_cameraSeekToken;
        m_primarySeekIsPending = false;
        m_cameraSeekIsPending = false;
        if (m_primaryPlayer)
            m_primaryPlayer->cancelPendingSeeks();
        if (m_cameraPlayer)
            m_cameraPlayer->cancelPendingSeeks();
    }
}

void EditorPlaybackController::handleAuditionLifecycleChange() {
    switch (m_lifecycle.kind) {
    case EditorPlaybackLifecycle::Kind::ready:
        startPendingAuditionIfReady();
        break;
    case EditorPlaybackLifecycle::Kind::failed:
    case EditorPlaybackLifecycle::Kind::empty:
        cancelCameraSyncAudition();
        break;
    case EditorPlaybackLifecycle::Kind::preparing:
        break;
    }
}

void EditorPlaybackController::startPendingAuditionIfReady() {
    if (!m_pendingAudition || m_lifecycle.kind != EditorPlaybackLifecycle::Kind::ready ||
        m_cameraTimingRevision == m_pendingAudition->previousRevision)
        return;
    const auto request = *m_pendingAudition;
    m_pendingAudition.reset();
    m_activeAuditionID = request.id;
    const double startTime = std::max(request.outputTime - 0.35, 0.0);
    m_auditionEndTime = std::min(request.outputTime + 1.25, m_duration);
    seek(startTime, true, true);
    // The media clock decides: exact seek and decoder startup must not
    // consume the short review window. At most 100 x 40 ms.
    m_auditionTicks = 0;
    m_auditionTimer.disconnect(this);
    connect(&m_auditionTimer, &QTimer::timeout, this, [this, request] {
        if (m_activeAuditionID != request.id) {
            m_auditionTimer.stop();
            return;
        }
        if (m_latestOutputTime >= m_auditionEndTime - 0.015 || ++m_auditionTicks >= 100)
            finishAudition(request.id, request.outputTime);
    });
    m_auditionTimer.start();
}

void EditorPlaybackController::finishAudition(const QUuid &id, double outputTime) {
    if (m_activeAuditionID != id)
        return;
    m_auditionTimer.stop();
    pause();
    seek(outputTime, true);
    m_activeAuditionID = QUuid();
}

// Replaces only the camera transport after a sync-anchor edit; the
// audio-bearing primary and its output stay untouched.
void EditorPlaybackController::installCameraTimingUpdate(const EditorPreparedMedia &prepared,
                                                         quint64 requestedInstall,
                                                         std::function<void()> then) {
    if (!m_endpoints) {
        m_preparedMedia = prepared;
        then();
        return;
    }
    QPointer<EditorPlaybackController> self(this);
    const auto camera = prepared.plan().camera
                            ? m_transportFactory(prepared, EditorPlaybackRole::camera, true)
                            : std::nullopt;
    const auto replacement = camera ? camera->transport : nullptr;
    const auto output = camera ? camera->output : nullptr;
    const double target = EditorPlaybackClockPolicy::clampedTime(m_latestOutputTime, m_duration);
    const bool available = prepared.plan().camera && prepared.plan().camera->contains(target);
    auto finishWith = [self, prepared, replacement, output, target, requestedInstall,
                       then](std::optional<QImage> first) {
        if (!self)
            return;
        auto &c = *self;
        if (c.m_installToken != requestedInstall) {
            if (replacement)
                replacement->pause();
            then();
            return;
        }
        ++c.m_cameraSeekToken;
        c.m_cameraSeekIsPending = false;
        if (c.m_cameraPlayer) {
            c.m_cameraPlayer->cancelPendingSeeks();
            c.m_cameraPlayer->pause();
        }
        c.m_cameraPlayer = replacement;
        c.m_preparedMedia = prepared;
        c.m_cameraFrameRate = cameraFrameRateOf(prepared);
        if (first)
            c.m_pausedCameraImage = std::move(first);
        if (c.m_endpoints)
            c.m_endpoints = EditorPlaybackMediaEndpoints{c.m_endpoints->generation,
                                                         c.m_endpoints->screenOutput, output};
        c.m_lastCameraAvailability = c.cameraIsAvailable(target);
        c.advanceDiscontinuity();
        emit c.stateChanged();
        if (replacement && c.m_lastCameraAvailability) {
            if (c.m_isPlaying && c.m_primaryPlayer) {
                const double master = EditorPlaybackClockPolicy::clampedTime(
                    c.m_primaryPlayer->currentTime(), c.m_duration);
                replacement->play(master, c.m_uptime() + 0.010, c.m_primaryPlayer->rate());
            } else {
                replacement->pause();
            }
        }
        then();
    };
    auto afterSeek = [self, output, available, target, finishWith] {
        if (!self)
            return;
        if (output && available)
            output->requestInitialFrame(target, finishWith);
        else
            finishWith(std::nullopt);
    };
    if (replacement && available)
        replacement->seek(target, 0, 0, [afterSeek](bool) { afterSeek(); });
    else
        afterSeek();
}

void EditorPlaybackController::togglePlayback() {
    m_isPlaying ? pause() : play();
}

// Space must survive a short `.preparing` window after a timeline edit.
void EditorPlaybackController::togglePlaybackFromUserIntent() {
    if (canPlay()) {
        m_deferredPlaybackIntent = false;
        togglePlayback();
        return;
    }
    if (m_lifecycle.kind == EditorPlaybackLifecycle::Kind::preparing)
        m_deferredPlaybackIntent = !m_deferredPlaybackIntent;
}

void EditorPlaybackController::play() {
    if (!m_isPreviewActive || !canPlay())
        return;
    if (m_latestOutputTime >= m_duration - 0.0001) {
        seek(0, true, true);
        return;
    }
    startPlaybackFromCurrentPosition();
}

void EditorPlaybackController::startPlaybackFromCurrentPosition() {
    if (!m_isPreviewActive || !canPlay() || !m_primaryPlayer)
        return;
    if (m_hoverPreviewTime || m_primarySeekIsPending || m_scrubIsActive) {
        // Land exactly on the logical playhead first, then start.
        cancelScrubScheduling();
        m_scrubIsActive = false;
        endHoverPreview(false);
        seek(m_latestOutputTime, true, true);
        return;
    }
    cancelScrubScheduling();
    m_scrubIsActive = false;
    m_primarySeekIsPending = false;
    cancelPausedFrameDecode();
    const quint64 requestedStart = ++m_playbackStartToken;
    const auto requestedGeneration =
        m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
    const double target = EditorPlaybackClockPolicy::clampedTime(m_latestOutputTime, m_duration);
    setPlaying(true);

    // SYNC-001: the audio-bearing master must not start while the camera
    // transport is still seeking, or the camera stays behind by that latency.
    if (!m_cameraPlayer || !cameraIsAvailable(target)) {
        m_pausedScreenImage.reset();
        m_pausedCameraImage.reset();
        emit framesChanged();
        resetPlaybackAnchor(target);
        if (std::abs(m_playbackRate - 1.0f) < 1e-4f)
            m_primaryPlayer->play();
        else
            m_primaryPlayer->playImmediately(m_playbackRate);
        synchronizeCamera(target, true);
        notifyTimeline();
        return;
    }
    m_primaryPlayer->pause();
    m_cameraPlayer->pause();
    m_cameraPlayer->cancelPendingSeeks();
    const quint64 requestedCameraSeek = ++m_cameraSeekToken;
    m_cameraSeekIsPending = true;
    QPointer<EditorPlaybackController> self(this);
    m_cameraPlayer->seek(target, 0, 0, [self, requestedStart, requestedCameraSeek,
                                        requestedGeneration, target](bool finished) {
        if (!self)
            return;
        auto &c = *self;
        const auto generation =
            c.m_endpoints ? std::optional(c.m_endpoints->generation) : std::nullopt;
        if (c.m_playbackStartToken != requestedStart || c.m_cameraSeekToken != requestedCameraSeek ||
            generation != requestedGeneration)
            return;
        c.m_cameraSeekIsPending = false;
        if (!finished || !c.m_isPlaying || !c.cameraIsAvailable(target)) {
            c.setPlaying(false);
            if (c.m_primaryPlayer)
                c.m_primaryPlayer->pause();
            if (c.m_cameraPlayer)
                c.m_cameraPlayer->pause();
            c.refreshPausedFrames(target);
            return;
        }
        c.m_pausedScreenImage.reset();
        c.m_pausedCameraImage.reset();
        emit c.framesChanged();
        c.resetPlaybackAnchor(target);
        // SYNC-002: both transports start on one future host-clock edge.
        const double hostTime = c.m_uptime() + 0.015;
        if (c.m_primaryPlayer)
            c.m_primaryPlayer->play(target, hostTime, c.m_playbackRate);
        if (c.m_cameraPlayer)
            c.m_cameraPlayer->play(target, hostTime, c.m_playbackRate);
        c.notifyTimeline();
    });
}

void EditorPlaybackController::setPlaybackRate(float rate) {
    const float clamped = std::isfinite(rate) ? std::clamp(rate, 0.5f, 2.0f) : 1.0f;
    if (std::abs(clamped - m_playbackRate) < 1e-4f)
        return;
    m_playbackRate = clamped;
    if (m_isPlaying && m_primaryPlayer) {
        const double current = EditorPlaybackClockPolicy::clampedTime(m_latestOutputTime, m_duration);
        resetPlaybackAnchor(current);
        m_primaryPlayer->playImmediately(m_playbackRate);
        synchronizeCamera(current, true);
    }
    emit stateChanged();
}

void EditorPlaybackController::setLoopPlaybackEnabled(bool enabled) {
    if (m_loopPlaybackEnabled == enabled)
        return;
    m_loopPlaybackEnabled = enabled;
    emit stateChanged();
}

void EditorPlaybackController::setSeekAutoPlayEnabled(bool enabled) {
    if (m_seekAutoPlayEnabled == enabled)
        return;
    m_seekAutoPlayEnabled = enabled;
    emit stateChanged();
}

// The controller owns editing playback only; export has its own readers.
void EditorPlaybackController::setPreviewActive(bool active) {
    if (active == m_isPreviewActive)
        return;
    m_isPreviewActive = active;
    if (active) {
        refreshPausedFrames(m_latestOutputTime);
        return;
    }
    m_deferredPlaybackIntent = false;
    endHoverPreview();
    pause();
    ++m_playbackStartToken;
    ++m_cameraSeekToken;
    ++m_seekToken;
    m_primarySeekIsPending = false;
    m_cameraSeekIsPending = false;
    if (m_primaryPlayer) {
        m_primaryPlayer->pause();
        m_primaryPlayer->cancelPendingSeeks();
    }
    if (m_cameraPlayer) {
        m_cameraPlayer->pause();
        m_cameraPlayer->cancelPendingSeeks();
    }
    cancelPausedFrameDecode();
}

void EditorPlaybackController::pause(bool revealingPlayhead) {
    if (!m_isPlaying)
        return;
    // Editing a visible timeline object must not scroll away from the
    // pointer merely because editing also stops playback.
    const bool previousReveal = m_allowsViewportReveal;
    m_allowsViewportReveal = revealingPlayhead;
    struct Restore {
        bool &value;
        bool previous;
        ~Restore() {
            value = previous;
        }
    } restore{m_allowsViewportReveal, previousReveal};
    ++m_playbackStartToken;
    ++m_cameraSeekToken;
    m_cameraSeekIsPending = false;
    if (m_cameraPlayer)
        m_cameraPlayer->cancelPendingSeeks();
    if (!m_primaryPlayer) {
        setPlaying(false);
        return;
    }
    // Sample after pausing: the transport freezes at its own time, which can
    // be a clock tick past anything read before the pause.
    m_primaryPlayer->pause();
    const double sampled =
        EditorPlaybackClockPolicy::clampedTime(m_primaryPlayer->currentTime(), m_duration);
    if (m_cameraPlayer)
        m_cameraPlayer->pause();
    setPlaying(false);
    m_primarySeekIsPending = false;
    setLatestOutputTime(sampled);
    resetPlaybackAnchor(sampled);
    // Pausing at the transport's own sample is not a discontinuity: the live
    // frame bridges until the exact paused pair replaces it.
    refreshPausedFrames(sampled);
}

void EditorPlaybackController::seek(double requestedTime, bool pausing, bool resumeAfterCompletion,
                                   bool loadsPausedFrame) {
    if (!m_primaryPlayer) {
        setLatestOutputTime(requestedTime);
        return;
    }
    // An explicit seek takes over the transport; hover preview yields.
    endHoverPreview(false);
    const double target = EditorPlaybackClockPolicy::clampedTime(requestedTime, m_duration);
    ++m_playbackStartToken;
    ++m_cameraSeekToken;
    m_cameraSeekIsPending = false;
    if (m_cameraPlayer)
        m_cameraPlayer->cancelPendingSeeks();
    const quint64 requestedSeek = ++m_seekToken;
    const auto requestedGeneration =
        m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
    m_primarySeekIsPending = true;
    if (pausing) {
        m_primaryPlayer->pause();
        if (m_cameraPlayer)
            m_cameraPlayer->pause();
        setPlaying(false);
    }
    m_primaryPlayer->cancelPendingSeeks();
    cancelPausedFrameDecode();
    // Keep the previous paused picture until the exact seek and new decode
    // land; a briefly stale frame is far better than black while scrubbing.
    setLatestOutputTime(target);
    resetPlaybackAnchor(target);
    advanceDiscontinuity();
    QPointer<EditorPlaybackController> self(this);
    // Allow fast O(1) keyframe seek on 4K/8K jumps:
    // - Playing / resume jumps land immediately on the keyframe and lock A/V clock.
    // - Paused jumps with loadsPausedFrame land immediately on the keyframe (~15ms)
    //   and then refreshPausedFrames() refines to the exact frame asynchronously.
    const double seekTolerance =
        (resumeAfterCompletion || !pausing || loadsPausedFrame) ? 0.25 : 0.0;
    m_primaryPlayer->seek(target, seekTolerance, seekTolerance,
                          [self, requestedSeek, requestedGeneration, target, resumeAfterCompletion,
                           loadsPausedFrame](bool finished) {
                              if (!self)
                                  return;
                              auto &c = *self;
                              const auto generation = c.m_endpoints
                                                          ? std::optional(c.m_endpoints->generation)
                                                          : std::nullopt;
                              if (c.m_seekToken != requestedSeek || generation != requestedGeneration)
                                  return;
                              const bool wasPending = c.m_primarySeekIsPending;
                              c.m_primarySeekIsPending = false;
                              if (wasPending)
                                  emit c.framesChanged();
                              if (!finished)
                                  return;
                              const double landed =
                                  ((resumeAfterCompletion || c.m_isPlaying) && c.m_primaryPlayer)
                                      ? c.m_primaryPlayer->currentTime()
                                      : target;
                              c.setLatestOutputTime(landed);
                              c.resetPlaybackAnchor(landed);
                              if (resumeAfterCompletion) {
                                  c.startPlaybackFromCurrentPosition();
                              } else if (!c.m_isPlaying) {
                                  c.synchronizeCamera(target, true);
                                  if (loadsPausedFrame)
                                      c.refreshPausedFrames(target, requestedSeek);
                                  else
                                      // A throttled scrub seek is already decoded by the
                                      // transport; publish once it lands.
                                      c.advanceDiscontinuity();
                              } else {
                                  c.synchronizeCamera(target, true);
                                  c.notifyTimeline();
                              }
                          });
}

std::optional<EditorPlaybackRenderTick>
EditorPlaybackController::renderTick(std::optional<double> itemTimeForDisplay,
                                     std::optional<double> uptimeOverride) {
    if (!m_primaryPlayer || !m_endpoints)
        return std::nullopt;
    const double uptime = uptimeOverride.value_or(m_uptime());
    const double sampled = m_primaryPlayer->currentTime();
    double time;
    if (itemTimeForDisplay && std::isfinite(*itemTimeForDisplay) && *itemTimeForDisplay >= 0)
        time = EditorPlaybackClockPolicy::clampedTime(*itemTimeForDisplay, m_duration);
    else
        time = EditorPlaybackClockPolicy::resolvedTime(
            sampled, m_playbackAnchorTime, m_playbackAnchorUptime, uptime,
            m_primaryPlayer->rate(), m_primaryPlayer->clockIsAdvancing(), m_duration);
    if (std::isfinite(sampled) && sampled >= 0)
        resetPlaybackAnchor(time, uptime);
    m_defersTimelineNotification = true;
    setLatestOutputTime(time);
    m_defersTimelineNotification = false;
    const bool availability = cameraIsAvailable(time);
    if (availability != m_lastCameraAvailability) {
        m_lastCameraAvailability = availability;
        advanceDiscontinuity();
    }
    synchronizeCamera(time);
    return EditorPlaybackRenderTick{m_endpoints->generation, m_discontinuityID, time, availability,
                                    m_isPlaying};
}

std::optional<EditorPlaybackRenderTick> EditorPlaybackController::tickAt(double time,
                                                                         bool playing) const {
    if (!m_endpoints)
        return std::nullopt;
    const double clamped = EditorPlaybackClockPolicy::clampedTime(time, m_duration);
    return EditorPlaybackRenderTick{m_endpoints->generation, m_discontinuityID, clamped,
                                    cameraIsAvailable(clamped), playing};
}

std::optional<EditorPlaybackRenderTick> EditorPlaybackController::stationaryRenderTick() const {
    return tickAt(m_scrubIsActive ? m_scrubPreviewTime.value_or(m_latestOutputTime)
                                  : m_latestOutputTime,
                  false);
}

// Only the canvas consumes the hovered time; playhead, timecode and overview
// keep reading outputTime.
std::optional<EditorPlaybackRenderTick> EditorPlaybackController::hoverRenderTick() const {
    if (!m_hoverPreviewTime)
        return std::nullopt;
    return tickAt(*m_hoverPreviewTime, false);
}

void EditorPlaybackController::invalidate() {
    ++m_installToken;
    m_deferredPlaybackIntent = false;
    cancelScrubScheduling();
    m_scrubIsActive = false;
    m_primarySeekIsPending = false;
    teardownTransport(true);
    setLifecycle({EditorPlaybackLifecycle::Kind::empty});
    setCameraTimingRevision(0);
    m_errorMessage.clear();
}

void EditorPlaybackController::synchronizeCamera(double time, bool force) {
    if (!m_primaryPlayer || !m_cameraPlayer || !m_preparedMedia)
        return;
    const auto &plan = m_preparedMedia->plan();
    const bool available = plan.camera && plan.camera->contains(time);
    const auto action = EditorCameraSyncPolicy::action(
        time, available, m_cameraPlayer->currentTime(), m_primaryPlayer->rate(),
        m_cameraPlayer->rate(), m_cameraFrameRate, m_cameraSeekIsPending, force);
    using K = EditorCameraSyncAction::Kind;
    switch (action.kind) {
    case K::pauseAndHide:
        m_cameraPlayer->pause();
        ++m_cameraSeekToken;
        m_cameraSeekIsPending = false;
        break;
    case K::waitForPendingSeek:
    case K::none:
        break;
    case K::matchRate:
        if (action.rate == 0)
            m_cameraPlayer->pause();
        else
            m_cameraPlayer->playImmediately(action.rate);
        break;
    case K::seek: {
        const quint64 requestedCameraSeek = ++m_cameraSeekToken;
        const auto requestedGeneration =
            m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
        m_cameraSeekIsPending = true;
        if (force)
            m_cameraPlayer->cancelPendingSeeks();
        const double tolerance = force ? 0 : action.tolerance;
        QPointer<EditorPlaybackController> self(this);
        const double target = action.target;
        m_cameraPlayer->seek(target, tolerance, tolerance,
                             [self, requestedCameraSeek, requestedGeneration, target](bool finished) {
                                 if (!self)
                                     return;
                                 auto &c = *self;
                                 const auto generation =
                                     c.m_endpoints ? std::optional(c.m_endpoints->generation)
                                                   : std::nullopt;
                                 if (c.m_cameraSeekToken != requestedCameraSeek ||
                                     generation != requestedGeneration)
                                     return;
                                 c.m_cameraSeekIsPending = false;
                                 if (!finished) {
                                     // A stale camera position must not keep compositing;
                                     // the next sync cycle retries.
                                     if (c.m_cameraPlayer)
                                         c.m_cameraPlayer->pause();
                                     return;
                                 }
                                 if (!c.cameraIsAvailable(target))
                                     return;
                                 if (c.m_isPlaying && c.m_primaryPlayer) {
                                     // PRE-SYNC-002: rejoin at the master's current time
                                     // instead of baking the seek latency in.
                                     const double master = EditorPlaybackClockPolicy::clampedTime(
                                         c.m_primaryPlayer->currentTime(), c.m_duration);
                                     if (c.m_cameraPlayer)
                                         c.m_cameraPlayer->play(master, c.m_uptime() + 0.010,
                                                                c.m_primaryPlayer->rate());
                                 } else {
                                     if (c.m_cameraPlayer)
                                         c.m_cameraPlayer->pause();
                                     // Publish the landed auxiliary frame, hover seeks too.
                                     c.advanceDiscontinuity();
                                 }
                             });
        break;
    }
    }
}

void EditorPlaybackController::installObservers() {
    removeObservers();
    if (!m_primaryPlayer)
        return;
    QPointer<EditorPlaybackController> self(this);
    m_primaryPlayer->setEventHandlers(
        [self] {
            QMetaObject::invokeMethod(
                self, [self] {
                    if (!self)
                        return;
                    if (self->m_loopPlaybackEnabled && self->m_isPreviewActive && self->canPlay())
                        self->seek(0, true, true, false);
                    else
                        self->seek(0, true);
                },
                Qt::QueuedConnection);
        },
        [self](QString message) {
            if (message.isEmpty())
                message = "预览播放失败";
            QMetaObject::invokeMethod(
                self,
                [self, message] {
                    if (!self)
                        return;
                    auto &c = *self;
                    if (c.m_primaryPlayer)
                        c.m_primaryPlayer->pause();
                    if (c.m_cameraPlayer)
                        c.m_cameraPlayer->pause();
                    ++c.m_playbackStartToken;
                    ++c.m_cameraSeekToken;
                    c.m_cameraSeekIsPending = false;
                    c.setPlaying(false);
                    c.m_deferredPlaybackIntent = false;
                    c.m_errorMessage = message;
                    c.setLifecycle(EditorPlaybackLifecycle::failed(message));
                },
                Qt::QueuedConnection);
        });
}

void EditorPlaybackController::removeObservers() {
    if (m_primaryPlayer)
        m_primaryPlayer->setEventHandlers({}, {});
}

bool EditorPlaybackController::cameraIsAvailable(double time) const {
    return m_cameraPlayer && m_preparedMedia && m_preparedMedia->plan().camera &&
           m_preparedMedia->plan().camera->contains(time);
}

void EditorPlaybackController::teardownTransport(bool resetTime) {
    ++m_playbackStartToken;
    cancelScrubScheduling();
    m_scrubIsActive = false;
    endHoverPreview(false);
    m_primarySeekIsPending = false;
    cancelPausedFrameDecode();
    removeObservers();
    if (m_primaryPlayer)
        m_primaryPlayer->pause();
    if (m_cameraPlayer)
        m_cameraPlayer->pause();
    m_primaryPlayer.reset();
    m_cameraPlayer.reset();
    m_preparedMedia.reset();
    m_endpoints.reset();
    m_pausedScreenImage.reset();
    m_pausedCameraImage.reset();
    setPlaying(false);
    ++m_cameraSeekToken;
    m_cameraSeekIsPending = false;
    setDuration(0);
    if (resetTime)
        setLatestOutputTime(0);
    advanceDiscontinuity();
    emit stateChanged();
}

void EditorPlaybackController::advanceDiscontinuity() {
    ++m_discontinuityID;
    emit framesChanged();
}

void EditorPlaybackController::resetPlaybackAnchor(double time, std::optional<double> uptime) {
    m_playbackAnchorTime = std::isfinite(time) ? std::max(time, 0.0) : 0;
    m_playbackAnchorUptime = uptime.value_or(m_uptime());
}

double EditorPlaybackController::cameraFrameRateOf(const EditorPreparedMedia &media) {
    return media.payload->inventories.camera.videoFrameRate.value_or(30);
}

// PRE-014/PRE-018: the screen and camera pictures decode concurrently; the
// refresh costs the slower branch, not their sum.
void EditorPlaybackController::refreshPausedFrames(double time, std::optional<quint64> seekToken) {
    if (!m_isPreviewActive || !m_preparedMedia || m_isPlaying || !m_pausedFrameDecoder)
        return;
    const auto media = *m_preparedMedia;
    const quint64 requestedSeek = seekToken.value_or(m_seekToken);
    const int fps = std::max(m_frameRate, 1);
    const double frame = std::floor(EditorPlaybackClockPolicy::clampedTime(time, m_duration) * fps);
    const double requestedTime = frame / fps;
    const bool shouldLoadCamera = cameraIsAvailable(requestedTime);
    cancelPausedFrameDecode();
    const auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_pausedFrameCancelled = cancelled;
    const quint64 requestedDecode = m_pausedFrameDecodeToken;
    const auto decoder = m_pausedFrameDecoder;
    const auto decode = [decoder, media, requestedTime, cancelled](EditorPlaybackRole role) {
        return QtConcurrent::run([decoder, media, role, requestedTime, cancelled] {
            try {
                return decoder(media, role, requestedTime, [cancelled] { return cancelled->load(); });
            } catch (...) {
                return std::optional<QImage>();
            }
        });
    };
    struct Pair {
        std::optional<QImage> screen, camera;
        int remaining = 0;
    };
    auto pair = std::make_shared<Pair>();
    pair->remaining = shouldLoadCamera ? 2 : 1;
    QPointer<EditorPlaybackController> self(this);
    auto publish = [self, pair, cancelled, requestedSeek, requestedDecode, shouldLoadCamera,
                    generation = media.generation] {
        if (--pair->remaining > 0 || !self || cancelled->load())
            return;
        auto &c = *self;
        if (!c.m_preparedMedia || c.m_preparedMedia->generation != generation ||
            c.m_seekToken != requestedSeek || c.m_pausedFrameDecodeToken != requestedDecode ||
            c.m_isPlaying)
            return;
        if (pair->screen)
            c.m_pausedScreenImage = pair->screen;
        if (pair->camera)
            c.m_pausedCameraImage = pair->camera;
        else if (!shouldLoadCamera)
            c.m_pausedCameraImage.reset();
        c.m_pausedFrameCancelled.reset();
        emit c.framesChanged();
    };
    decode(EditorPlaybackRole::screen).then(this, [pair, publish](std::optional<QImage> image) {
        pair->screen = std::move(image);
        publish();
    });
    if (shouldLoadCamera)
        decode(EditorPlaybackRole::camera).then(this, [pair, publish](std::optional<QImage> image) {
            pair->camera = std::move(image);
            publish();
        });
}

void EditorPlaybackController::cancelPausedFrameDecode() {
    ++m_pausedFrameDecodeToken;
    if (m_pausedFrameCancelled)
        m_pausedFrameCancelled->store(true);
    m_pausedFrameCancelled.reset();
}

// PRE-005/EDT-004: pointer motion owns a cheap logical clock; exact seeks
// chase the latest target one at a time. Mouse-up is exact.
void EditorPlaybackController::beginScrubbing() {
    if (m_scrubIsActive || !m_primaryPlayer)
        return;
    endHoverPreview(false);
    ++m_playbackStartToken;
    ++m_cameraSeekToken;
    m_cameraSeekIsPending = false;
    if (m_cameraPlayer)
        m_cameraPlayer->cancelPendingSeeks();
    cancelScrubScheduling();
    m_scrubIsActive = true;
    m_scrubPreviewTime = m_latestOutputTime;
    m_primaryPlayer->pause();
    if (m_cameraPlayer)
        m_cameraPlayer->pause();
    m_primaryPlayer->cancelPendingSeeks();
    setPlaying(false);
    cancelPausedFrameDecode();
    // The live output frame remains the fallback; stale exact paused
    // pictures must not cover newly landed scrub frames.
    m_pausedScreenImage.reset();
    m_pausedCameraImage.reset();
    emit framesChanged();
}

void EditorPlaybackController::updateScrubbing(double requestedTime) {
    if (!m_primaryPlayer)
        return;
    if (!m_scrubIsActive)
        beginScrubbing();
    const double target = EditorPlaybackClockPolicy::clampedTime(requestedTime, m_duration);
    // The pointer clock never waits for decoding, and a landed seek never
    // pulls it backwards.
    setLatestOutputTime(target);
    resetPlaybackAnchor(target);
    m_scrubSeekCoalescer.update(target);
    scheduleScrubSeekIfNeeded();
}

void EditorPlaybackController::endScrubbing() {
    if (!m_scrubIsActive)
        return;
    const double finalTime = m_scrubSeekCoalescer.pendingTarget.value_or(m_latestOutputTime);
    m_scrubIsActive = false;
    cancelScrubScheduling();
    seek(finalTime, true, m_seekAutoPlayEnabled, !m_seekAutoPlayEnabled);
}

void EditorPlaybackController::scheduleScrubSeekIfNeeded() {
    if (!m_scrubIsActive || m_scrubSeekInFlight || !m_primaryPlayer)
        return;
    const auto target = m_scrubSeekCoalescer.takePending();
    if (!target)
        return;
    const quint64 session = m_scrubSeekGeneration;
    const auto generation = m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
    const quint64 token = ++m_seekToken;
    m_primarySeekIsPending = true;
    m_scrubSeekInFlight = true;
    QPointer<EditorPlaybackController> self(this);
    // At most one seek in flight; use keyframe-tolerant scrubbing so 4K/8K videos
    // respond instantaneously while dragging, with exact frame landing on scrub end.
    m_primaryPlayer->seek(*target, 0.5, 0.5, [self, session, generation, token,
                                              target = *target](bool finished) {
        if (!self)
            return;
        auto &c = *self;
        if (c.m_scrubSeekGeneration != session)
            return;
        c.m_scrubSeekInFlight = false;
        const auto current =
            c.m_endpoints ? std::optional(c.m_endpoints->generation) : std::nullopt;
        if (!c.m_scrubIsActive || current != generation || c.m_seekToken != token)
            return;
        c.m_primarySeekIsPending = false;
        if (finished) {
            c.m_scrubPreviewTime = target;
            c.synchronizeCamera(target, true);
            c.advanceDiscontinuity();
        }
        c.scheduleScrubSeekIfNeeded();
    });
}

void EditorPlaybackController::cancelScrubScheduling() {
    ++m_scrubSeekGeneration;
    m_scrubPreviewTime.reset();
    m_scrubSeekInFlight = false;
    m_scrubSeekCoalescer.cancel();
}

// EDT-030: only while paused. The landed transport position publishes the
// hovered time, one canvas redraw per landing.
void EditorPlaybackController::updateHoverPreview(double requestedTime) {
    if (m_isPlaying || m_scrubIsActive || !m_primaryPlayer)
        return;
    m_hoverSeekCoalescer.update(EditorPlaybackClockPolicy::clampedTime(requestedTime, m_duration));
    scheduleHoverSeekIfNeeded();
}

// Leaving the timeline falls back to the playhead's paused frame at once and
// returns the transport asynchronously. Entry points that take over the
// transport pass `restoreTransport = false`.
void EditorPlaybackController::endHoverPreview(bool restoreTransport) {
    const bool wasPreviewing = m_hoverPreviewTime.has_value();
    const bool needsTransportRestore = wasPreviewing || m_hoverSeekInFlightCount > 0;
    const bool hasScheduledHover =
        m_hoverSeekScheduled || m_hoverSeekCoalescer.pendingTarget.has_value();
    if (!needsTransportRestore && !hasScheduledHover)
        return;
    // Invalidate even before a seek published the hover time, so a late
    // landing cannot resurrect the hover frame.
    ++m_hoverSeekGeneration;
    ++m_hoverTaskToken;
    m_hoverSeekScheduled = false;
    m_hoverSeekCoalescer.cancel();
    m_hoverSeekInFlightCount = 0;
    if (wasPreviewing) {
        m_hoverPreviewTime.reset();
        emit framesChanged();
    }
    if (!needsTransportRestore || !m_primaryPlayer)
        return;
    m_primaryPlayer->cancelPendingSeeks();
    if (!restoreTransport)
        return;
    // The logical clock never left the playhead; only the physical position
    // returns, without a discontinuity.
    const double target = EditorPlaybackClockPolicy::clampedTime(m_latestOutputTime, m_duration);
    const quint64 requestedSeek = ++m_seekToken;
    const auto requestedGeneration =
        m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
    m_primaryPlayer->cancelPendingSeeks();
    QPointer<EditorPlaybackController> self(this);
    m_primaryPlayer->seek(target, 0.25, 0.25,
                          [self, requestedSeek, requestedGeneration, target](bool finished) {
                              if (!self)
                                  return;
                              const auto generation =
                                  self->m_endpoints ? std::optional(self->m_endpoints->generation)
                                                    : std::nullopt;
                              if (self->m_seekToken != requestedSeek ||
                                  generation != requestedGeneration || !finished)
                                  return;
                              self->synchronizeCamera(target, true);
                          });
}

void EditorPlaybackController::scheduleHoverSeekIfNeeded() {
    if (m_hoverSeekScheduled || m_hoverSeekInFlightCount != 0 || m_isPlaying || m_scrubIsActive)
        return;
    m_hoverSeekScheduled = true;
    const quint64 token = ++m_hoverTaskToken;
    QTimer::singleShot(0, this, [this, token] {
        if (token != m_hoverTaskToken)
            return;
        m_hoverSeekScheduled = false;
        if (m_isPlaying || m_scrubIsActive)
            return;
        if (const auto target = m_hoverSeekCoalescer.takePending())
            performHoverSeek(*target);
    });
}

void EditorPlaybackController::performHoverSeek(double target) {
    if (!m_primaryPlayer || m_isPlaying || m_scrubIsActive)
        return;
    const quint64 requestedHoverGeneration = m_hoverSeekGeneration;
    ++m_hoverSeekInFlightCount;
    const quint64 requestedSeek = ++m_seekToken;
    const auto requestedGeneration =
        m_endpoints ? std::optional(m_endpoints->generation) : std::nullopt;
    ++m_cameraSeekToken;
    m_cameraSeekIsPending = false;
    if (m_cameraPlayer)
        m_cameraPlayer->cancelPendingSeeks();
    m_primaryPlayer->cancelPendingSeeks();
    QPointer<EditorPlaybackController> self(this);
    m_primaryPlayer->seek(target, 0.5, 0.5, [self, requestedHoverGeneration, requestedSeek,
                                             requestedGeneration, target](bool finished) {
        if (!self)
            return;
        auto &c = *self;
        const bool belongsToCurrentSession = c.m_hoverSeekGeneration == requestedHoverGeneration;
        if (belongsToCurrentSession)
            c.m_hoverSeekInFlightCount = std::max(c.m_hoverSeekInFlightCount - 1, 0);
        const auto generation =
            c.m_endpoints ? std::optional(c.m_endpoints->generation) : std::nullopt;
        if (belongsToCurrentSession && c.m_seekToken == requestedSeek &&
            generation == requestedGeneration && finished) {
            // Publish only once the picture is in the output: one redraw,
            // no flash of the previous frame.
            c.m_hoverPreviewTime = target;
            c.synchronizeCamera(target, true);
            c.advanceDiscontinuity();
        }
        if (belongsToCurrentSession)
            c.scheduleHoverSeekIfNeeded();
    });
}
} // namespace dogsc
