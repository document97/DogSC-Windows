// DogSCApp/EditorMediaSession.swift: one editor generation's media inspection,
// shared output clock and preparation lifecycle. The platform supplies the
// preparation (Windows: TimelinePreviewMedia); AVComposition objects have no
// Windows counterpart, so preview/export consume the plan directly.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorSessionContext.h"
#include "EditorThumbnails.h"
#include "TimelineComposition.h"
#include "core/MediaAnalysis.h"
#include "core/MediaTimeline.h"
#include "core/ProjectTimeline.h"
#include "core/ProjectStyle.h"
#include "core/RecorderProject.h"
#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <QSizeF>
#include <atomic>
#include <functional>
#include <memory>
namespace dogsc {
// The complete identity of work that may change decoded media or its output
// clock. Visual styling and audio gain are evaluated downstream and must not
// reopen assets.
struct EditorMediaRequest {
    QString editorSessionID;
    std::optional<EditorMediaInput> source, camera, microphone;
    SourceSequence sourceSequence;
    std::optional<MediaManifest> mediaManifest;
    // Every record is kept: count/first/last fingerprints miss mid-track edits.
    QVector<PointerEvent> pointerEvents;
    // Multi-recording & external primary media support (Batch C).
    QString packagePath;
    QVector<RecordingSource> additionalSources;
    // Camera clock corrections are not part of the preparation identity; a
    // 40 ms sync nudge must not reopen every asset.
    bool operator==(const EditorMediaRequest &) const;
    bool matchesPreparationManifest(const std::optional<MediaManifest> &) const;
    // v0.1.8: A cut changes placement, not source-file metadata. Reuse only
    // within the same editor and verified file versions, with the same declared tracks.
    bool canReuseSourceTracks(const EditorMediaRequest &other) const;
    EditorMediaRequest updatingMediaManifest(std::optional<MediaManifest>) const;
};
struct EditorCameraTimingRequest {
    QString editorSessionID;
    SourceSequence sourceSequence;
    std::optional<MediaReference> cameraReference;
    bool operator==(const EditorCameraTimingRequest &) const = default;
};
struct EditorMediaInventories {
    MediaAssetInventory source, camera, microphone;
};
struct EditorPreparedMediaPayload {
    ProjectTimelineMediaPlan plan;
    EditorMediaInventories inventories;
    QSizeF sourceDisplaySize;
    std::optional<QSizeF> cameraDisplaySize;
    std::optional<NormalizedCrop> cameraContentCrop;
    // The validated slice tables preview and export read (AVComposition).
    std::optional<TimelineCompositionBundle> composition;
    // v0.1.8: true when inventories came from probed source tracks safe to reuse across cuts.
    bool reusableSourceTracks = false;
    // v0.2.0: BS.1770-4 lift-only calibration gain for microphone track (shared with export).
    float microphoneCalibrationGain = 1.0f;
};
struct EditorPreparedMedia {
    quint64 generation = 0;
    EditorMediaRequest request;
    std::shared_ptr<const EditorPreparedMediaPayload> payload;
    const ProjectTimelineMediaPlan &plan() const {
        return payload->plan;
    }
    double outputDuration() const {
        return payload->plan.primary.outputDuration();
    }
};
// Thrown by a preparation to report cancellation rather than failure.
struct EditorMediaPreparationCancelled {};
enum class EditorMediaLifecycle { empty, preparing, ready, failed };

class EditorMediaSession : public QObject {
    Q_OBJECT
  public:
    // Runs on a worker thread. Throws std::exception (message shown to the
    // user) or EditorMediaPreparationCancelled.
    using Preparation = std::function<EditorPreparedMediaPayload(
        const EditorMediaRequest &, const std::function<bool()> &cancelled)>;
    explicit EditorMediaSession(Preparation, QObject *parent = nullptr);
    // `thumbnails` opens a frame decoder for a media file; without it the
    // thumbnail requests resolve to no picture.
    EditorMediaSession(Preparation, EditorThumbnailDecoderFactory thumbnails,
                       QObject *parent = nullptr);
    ~EditorMediaSession() override;

    EditorMediaLifecycle lifecycle() const {
        return m_lifecycle;
    }
    quint64 lifecycleGeneration() const {
        return m_stateGeneration;
    }
    // The ready media, or the last ready media while a re-preparation runs so
    // an in-flight edit does not blank the preview or silence the audio.
    const std::optional<EditorPreparedMedia> &prepared() const;
    EditorMediaInventories inventories() const;
    QSizeF sourceDisplaySize() const;
    std::optional<QSizeF> cameraDisplaySize() const;
    std::optional<NormalizedCrop> cameraContentCrop() const;
    const ProjectTimelineMediaPlan *mediaPlan() const;
    double outputDuration() const;
    QString errorMessage() const;
    quint64 cameraTimingRevision() const {
        return m_cameraTimingRevision;
    }
    QString cameraTimingErrorMessage() const {
        return m_cameraTimingError;
    }

    // A picture of the edited primary video at an output time, decoded off
    // the UI thread. Resolves to nothing once the prepared generation changed.
    QFuture<std::optional<QImage>> thumbnail(double outputTime,
                                             QSizeF maximumSize = QSizeF(640, 360),
                                             std::function<bool()> cancelled = {});
    // A 220 x 140 picture of the source file at a primary source time; the
    // pictures survive re-preparation of the same file, keyed by asset time.
    QFuture<std::optional<QImage>> filmstripThumbnail(double sourceTime, double tolerance,
                                                      std::function<bool()> cancelled = {});
    // Synchronous reuse restricted to a clip's retained source interval, keyed
    // by 1/600 s primary source time.
    QHash<qint64, QImage> filmstripCachedFrames(double sourceStart, double sourceDuration) const;

    void prepare(const EditorMediaRequest &);
    // Rebuilds only the camera clock; screen audio, microphone, waveforms and
    // file analysis remain alive.
    void updateCameraTiming(const EditorCameraTimingRequest &);
    void invalidate();

  signals:
    void stateChanged();
    void cameraTimingChanged();

  private:
    void setState(EditorMediaLifecycle, quint64 generation);
    Preparation m_preparation;
    EditorMediaLifecycle m_lifecycle = EditorMediaLifecycle::empty;
    quint64 m_stateGeneration = 0;
    std::optional<EditorPreparedMedia> m_ready, m_lastReady;
    QString m_failure;
    std::optional<EditorMediaRequest> m_currentRequest;
    std::optional<EditorCameraTimingRequest> m_latestCameraTiming;
    quint64 m_generation = 0, m_cameraTimingGeneration = 0, m_cameraTimingRevision = 0;
    QString m_cameraTimingError;
    std::shared_ptr<std::atomic_bool> m_cancelled;

    std::shared_ptr<EditorMediaThumbnailDecoder> m_thumbnailDecoder, m_filmstripDecoder;
    std::optional<EditorMediaInput> m_filmstripInput;
    // Source-time-indexed references also survive virtualization; a single
    // last-decoded poster would put an unrelated moment into every new clip.
    QHash<qint64, QImage> m_filmstripFrames;
    QVector<qint64> m_filmstripFrameOrder;
    quint64 m_filmstripSourceGeneration = 0;
    std::shared_ptr<std::atomic_bool> m_alive = std::make_shared<std::atomic_bool>(true);
    QThreadPool m_thumbnailPool;
};
} // namespace dogsc
