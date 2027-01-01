// DogSCApp/EditorPlaybackController.swift with its Scrubbing, PausedFrames,
// HoverPreview and TimelineObserver extensions: the editor's sole transport
// owner. AVPlayer/AVPlayerItemVideoOutput become the abstract transport and
// video output below; the Windows media engine implements them.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorMediaSession.h"
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUuid>
#include <functional>
#include <memory>
#include <optional>
namespace dogsc {
struct EditorPlaybackLifecycle {
    enum class Kind { empty, preparing, ready, failed };
    Kind kind = Kind::empty;
    quint64 generation = 0;
    QString message;
    bool operator==(const EditorPlaybackLifecycle &) const = default;
    static EditorPlaybackLifecycle ready(quint64 generation) {
        return {Kind::ready, generation, {}};
    }
    static EditorPlaybackLifecycle failed(QString message) {
        return {Kind::failed, 0, std::move(message)};
    }
};

// One immutable display-refresh sample. Scene evaluation and video-output
// lookup consume this exact value. The item time is the output time.
struct EditorPlaybackRenderTick {
    quint64 mediaGeneration = 0, discontinuityID = 0;
    double outputTime = 0;
    bool cameraIsAvailable = false, isPlaying = false;
    bool operator==(const EditorPlaybackRenderTick &) const = default;
};

namespace EditorPlaybackClockPolicy {
double clampedTime(double time, double duration);
// PRE-SYNC-001: the audio-bearing transport is the master clock; the
// monotonic anchor is only a fallback while it cannot vend a numeric time.
double resolvedTime(double playerTime, double anchorTime, double anchorUptime, double uptime,
                    float rate, bool transportIsAdvancing, double duration);
} // namespace EditorPlaybackClockPolicy

struct EditorScrubSeekCoalescer {
    std::optional<double> pendingTarget;
    void update(double target) {
        pendingTarget = target;
    }
    std::optional<double> takePending() {
        auto value = pendingTarget;
        pendingTarget.reset();
        return value;
    }
    void cancel() {
        pendingTarget.reset();
    }
};

struct EditorCameraSyncAction {
    enum class Kind { pauseAndHide, waitForPendingSeek, seek, matchRate, none };
    Kind kind = Kind::none;
    double target = 0, tolerance = 0;
    float rate = 0;
    bool operator==(const EditorCameraSyncAction &) const = default;
};
namespace EditorCameraSyncPolicy {
// SYNC-002: drift is judged at the camera's own cadence (1.5 frames, at
// least 40 ms) and only material drift is repaired.
EditorCameraSyncAction action(double outputTime, bool isAvailable, double cameraTime,
                              float masterRate, float cameraRate, double cameraFrameRate,
                              bool hasPendingSeek, bool force);
} // namespace EditorCameraSyncPolicy

struct EditorPlaybackTimelineSnapshot {
    double outputTime = 0, duration = 0;
    bool isPlaying = false;
    bool allowsViewportReveal = true;
    bool operator==(const EditorPlaybackTimelineSnapshot &) const = default;
};

// Seconds on the monotonic clock shared by render ticks and the host-time
// edges that start several transports together.
double editorPlaybackUptime();

// The AVPlayer surface used by the controller. Completions and events are
// delivered on the controller's thread. A seek that is cancelled or replaced
// completes with `false`.
class EditorPlaybackTransport {
  public:
    virtual ~EditorPlaybackTransport() = default;
    virtual double currentTime() const = 0; // NaN while not numeric
    virtual float rate() const = 0;
    virtual bool clockIsAdvancing() const = 0;
    virtual void play() = 0;
    virtual void playImmediately(float rate) = 0;
    // Starts at `itemTime` on the shared `hostTime` edge (editorPlaybackUptime).
    virtual void play(double itemTime, double hostTime, float rate) = 0;
    virtual void pause() = 0;
    virtual void cancelPendingSeeks() = 0;
    virtual void seek(double time, double toleranceBefore, double toleranceAfter,
                      std::function<void(bool finished)> completion) = 0;
    // The primary item's audio mix (system audio, segment gains, microphone).
    virtual void setAudio(const AudioStyle &, const QMap<QString, PrimarySegmentAudioOverrides> &) {}
    // Independent timeline audio clips (detached audio, BGM, SFX).
    virtual void setAudioClips(const QVector<AudioClip> &, const QString &packagePath,
                               float micCalibrationGain) {
        Q_UNUSED(packagePath);
        Q_UNUSED(micCalibrationGain);
    }
    // Output-timeline speech activity intervals for automatic audio ducking.
    virtual void setSpeechRanges(const QVector<std::pair<double, double>> &) {}
    virtual void setInteractionSound(const InteractionSoundMix &,
                                     const QVector<InteractionSoundEvent> &) {}
    // AVPlayerItemDidPlayToEndTime / FailedToPlayToEndTime.
    virtual void setEventHandlers(std::function<void()> didPlayToEnd,
                                  std::function<void(QString)> failed) {
        Q_UNUSED(didPlayToEnd);
        Q_UNUSED(failed);
    }
};

// The renderer pulls pixels from an output; it never owns the transport.
class EditorPlaybackVideoOutput {
  public:
    virtual ~EditorPlaybackVideoOutput() = default;
    // Waits briefly for the first picture the live output will vend at
    // `itemTime`; resolves to nothing when it does not arrive in time.
    virtual void requestInitialFrame(double itemTime,
                                     std::function<void(std::optional<QImage>)> completion) {
        Q_UNUSED(itemTime);
        completion(std::nullopt);
    }
};

enum class EditorPlaybackRole { screen, camera };
struct EditorPlaybackItem {
    std::shared_ptr<EditorPlaybackTransport> transport;
    std::shared_ptr<EditorPlaybackVideoOutput> output;
};
// Stable endpoints for one prepared media generation.
struct EditorPlaybackMediaEndpoints {
    quint64 generation = 0;
    std::shared_ptr<EditorPlaybackVideoOutput> screenOutput, cameraOutput;
};

class EditorPlaybackController : public QObject {
    Q_OBJECT
  public:
    // Creates the item for a role; the camera role is only requested when the
    // plan has a camera and may still return nothing.
    using TransportFactory = std::function<std::optional<EditorPlaybackItem>(
        const EditorPreparedMedia &, EditorPlaybackRole, bool isMuted)>;
    // Exact paused picture of a role at an output time, on a worker thread.
    using PausedFrameDecoder = std::function<std::optional<QImage>(
        const EditorPreparedMedia &, EditorPlaybackRole, double outputTime,
        const std::function<bool()> &cancelled)>;
    explicit EditorPlaybackController(TransportFactory, PausedFrameDecoder = {},
                                      std::function<double()> uptime = editorPlaybackUptime,
                                      QObject *parent = nullptr);
    ~EditorPlaybackController() override;

    const EditorPlaybackLifecycle &lifecycle() const {
        return m_lifecycle;
    }
    bool isPlaying() const {
        return m_isPlaying;
    }
    double duration() const {
        return m_duration;
    }
    double outputTime() const {
        return m_latestOutputTime;
    }
    const std::optional<EditorPlaybackMediaEndpoints> &endpoints() const {
        return m_endpoints;
    }
    const std::optional<QImage> &pausedScreenImage() const {
        return m_pausedScreenImage;
    }
    const std::optional<QImage> &pausedCameraImage() const {
        return m_pausedCameraImage;
    }
    quint64 discontinuityID() const {
        return m_discontinuityID;
    }
    QString errorMessage() const {
        return m_errorMessage;
    }
    quint64 cameraTimingRevision() const {
        return m_cameraTimingRevision;
    }
    std::optional<double> hoverPreviewTime() const {
        return m_hoverPreviewTime;
    }
    int frameRate() const {
        return m_frameRate;
    }
    bool isPreviewActive() const {
        return m_isPreviewActive;
    }
    float playbackRate() const {
        return m_playbackRate;
    }
    bool loopPlaybackEnabled() const {
        return m_loopPlaybackEnabled;
    }
    bool seekAutoPlayEnabled() const {
        return m_seekAutoPlayEnabled;
    }
    bool canPlay() const;
    bool scrubIsActive() const {
        return m_scrubIsActive;
    }
    bool cameraSyncAuditionIsActive() const {
        return m_pendingAudition.has_value() || !m_activeAuditionID.isNull();
    }
    EditorPlaybackTimelineSnapshot timelineSnapshot() const;

    void install(const std::optional<EditorPreparedMedia> &prepared, const AudioStyle &audio,
                 const QMap<QString, PrimarySegmentAudioOverrides> &overrides, int frameRate,
                 std::optional<double> initialTime = std::nullopt,
                 quint64 cameraTimingRevision = 0);
    void updateAudio(const AudioStyle &, const QMap<QString, PrimarySegmentAudioOverrides> &);
    void updateAudioClips(const QVector<AudioClip> &, const QString &packagePath);
    void updateSpeechRanges(const QVector<std::pair<double, double>> &ranges);
    void updateInteractionSound(const InteractionSoundMix &mix,
                                const QVector<InteractionSoundEvent> &events);
    void scheduleCameraSyncAudition(double outputTime);
    void cancelCameraSyncAudition();
    void togglePlayback();
    void togglePlaybackFromUserIntent();
    void play();
    void setPlaybackRate(float rate);
    void setLoopPlaybackEnabled(bool enabled);
    void setSeekAutoPlayEnabled(bool enabled);
    void setPreviewActive(bool active);
    void pause(bool revealingPlayhead = true);
    void seek(double time, bool pausing = true, bool resumeAfterCompletion = false,
              bool loadsPausedFrame = true);
    // Called by the canvas display refresh; the display item time, when the
    // output can provide it, is the canonical clock.
    std::optional<EditorPlaybackRenderTick>
    renderTick(std::optional<double> itemTimeForDisplay = std::nullopt,
               std::optional<double> uptime = std::nullopt);
    std::optional<EditorPlaybackRenderTick> stationaryRenderTick() const;
    std::optional<EditorPlaybackRenderTick> hoverRenderTick() const;
    void flushDeferredTimelineNotification();
    void invalidate();
    void synchronizeCamera(double time, bool force = false);
    bool cameraIsAvailable(double time) const;

    // PRE-005/EDT-004 scrubbing.
    void beginScrubbing();
    void updateScrubbing(double time);
    void endScrubbing();
    // EDT-030 hover preview: the canvas follows the pointer while the logical
    // clock stays on the playhead.
    void updateHoverPreview(double time);
    void endHoverPreview(bool restoreTransport = true);

  signals:
    // lifecycle, isPlaying, duration, endpoints, error or camera timing.
    void stateChanged();
    // Paused pictures, discontinuity or hover time: the canvas must redraw.
    void framesChanged();
    // The native timeline observer hub.
    void timelineChanged(const dogsc::EditorPlaybackTimelineSnapshot &snapshot);

  private:
    struct AuditionRequest {
        QUuid id;
        double outputTime = 0;
        quint64 previousRevision = 0;
    };
    void setLifecycle(EditorPlaybackLifecycle);
    void setPlaying(bool);
    void setDuration(double);
    void setLatestOutputTime(double);
    void setCameraTimingRevision(quint64);
    void notifyTimeline();
    void handleAuditionLifecycleChange();
    void startPendingAuditionIfReady();
    void finishAudition(const QUuid &id, double outputTime);
    void installCameraTimingUpdate(const EditorPreparedMedia &, quint64 requestedInstall,
                                   std::function<void()> then);
    void startPlaybackFromCurrentPosition();
    void installObservers();
    void removeObservers();
    void teardownTransport(bool resetTime);
    void advanceDiscontinuity();
    void resetPlaybackAnchor(double time, std::optional<double> uptime = std::nullopt);
    void refreshPausedFrames(double time, std::optional<quint64> seekToken = std::nullopt);
    void cancelPausedFrameDecode();
    void scheduleScrubSeekIfNeeded();
    void cancelScrubScheduling();
    void scheduleHoverSeekIfNeeded();
    void performHoverSeek(double target);
    std::optional<EditorPlaybackRenderTick> tickAt(double time, bool playing) const;
    static double cameraFrameRateOf(const EditorPreparedMedia &);

    TransportFactory m_transportFactory;
    PausedFrameDecoder m_pausedFrameDecoder;
    std::function<double()> m_uptime;

    EditorPlaybackLifecycle m_lifecycle;
    bool m_isPlaying = false;
    double m_duration = 0;
    std::optional<EditorPlaybackMediaEndpoints> m_endpoints;
    std::optional<QImage> m_pausedScreenImage, m_pausedCameraImage;
    quint64 m_discontinuityID = 0;
    QString m_errorMessage;
    quint64 m_cameraTimingRevision = 0;
    bool m_defersTimelineNotification = false, m_timelineNotificationIsPending = false;
    double m_latestOutputTime = 0;
    bool m_allowsViewportReveal = true;

    std::shared_ptr<EditorPlaybackTransport> m_primaryPlayer, m_cameraPlayer;
    std::optional<EditorPreparedMedia> m_preparedMedia;
    quint64 m_installToken = 0, m_seekToken = 0, m_playbackStartToken = 0, m_cameraSeekToken = 0;
    std::optional<AuditionRequest> m_pendingAudition;
    QUuid m_activeAuditionID;
    QTimer m_auditionTimer;
    int m_auditionTicks = 0;
    double m_auditionEndTime = 0;
    bool m_cameraSeekIsPending = false, m_lastCameraAvailability = false;
    double m_playbackAnchorTime = 0, m_playbackAnchorUptime = 0;
    quint64 m_pausedFrameDecodeToken = 0;
    std::shared_ptr<std::atomic_bool> m_pausedFrameCancelled;
    bool m_scrubSeekInFlight = false;
    EditorScrubSeekCoalescer m_scrubSeekCoalescer;
    bool m_scrubIsActive = false;
    quint64 m_scrubSeekGeneration = 0;
    std::optional<double> m_scrubPreviewTime;
    std::optional<double> m_hoverPreviewTime;
    bool m_hoverSeekScheduled = false;
    quint64 m_hoverTaskToken = 0;
    EditorScrubSeekCoalescer m_hoverSeekCoalescer;
    quint64 m_hoverSeekGeneration = 0;
    int m_hoverSeekInFlightCount = 0;
    bool m_primarySeekIsPending = false;
    int m_frameRate = 60;
    double m_cameraFrameRate = 30;
    bool m_deferredPlaybackIntent = false;
    bool m_isPreviewActive = true;
    float m_playbackRate = 1.0f;
    bool m_loopPlaybackEnabled = false;
    bool m_seekAutoPlayEnabled = false;
};
} // namespace dogsc
