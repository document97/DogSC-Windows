// The platform-neutral half of export: DogSCApp/EditorExportRequest.swift,
// ExportFileTransaction.swift, ExportStatus.swift, ExportProgressRelay.swift
// (its coalescer), ExportActivityWatchdog.swift and the error vocabulary of
// VideoExporter.swift. The Windows media pipeline lives in src/export.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "EditorMediaSession.h"
#include "core/RecorderProject.h"
#include <QDateTime>
#include <QHash>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace dogsc {
enum class ExportAssetRole {
    screenRecording,
    cameraRecording,
    microphoneRecording,
    wallpaper,
    sticker,
    videoOverlay,
    externalAudio
};
QString exportAssetRoleDisplayName(ExportAssetRole);
enum class ExportMediaKind { video, audio };
QString exportMediaKindDisplayName(ExportMediaKind);

// VideoExporterError. what() carries the localized description (UTF-8).
class ExportError : public std::runtime_error {
  public:
    enum class Kind {
        cancelled,
        cannotCreateSession,
        noAudioToExport,
        missingAssetReference,
        missingAssetFile,
        unreadableAsset,
        missingMediaTrack,
        invalidVideoGeometry,
        unusableMediaRange,
        cannotReadMediaTrack,
        exportFailed
    };
    explicit ExportError(Kind kind, ExportAssetRole role = ExportAssetRole::screenRecording,
                         ExportMediaKind media = ExportMediaKind::video, const QString &path = {},
                         const QString &reason = {});
    static ExportError failed(const QString &reason) {
        return ExportError(Kind::exportFailed, {}, {}, {}, reason);
    }
    Kind kind() const {
        return m_kind;
    }
    ExportAssetRole role() const {
        return m_role;
    }
    ExportMediaKind media() const {
        return m_media;
    }
    QString path() const {
        return m_path;
    }
    QString reason() const {
        return m_reason;
    }
    QString message() const {
        return QString::fromUtf8(what());
    }

  private:
    Kind m_kind;
    ExportAssetRole m_role;
    ExportMediaKind m_media;
    QString m_path, m_reason;
};

enum class ExportOutputKind { video, audio };
QString exportFileExtension(ExportOutputKind);

// The visible export window chosen by the editor. A ranged export keeps the
// project's authored timeline clock intact; only the encoded file is rebased
// to start at zero.
struct EditorExportScope {
    std::optional<MediaTimeRange> range; // nothing: the full project
    int selectedSegmentCount = 0;
    static EditorExportScope fullProject() {
        return {};
    }
    static EditorExportScope timelineRange(MediaTimeRange range, int selectedSegmentCount) {
        return {range, selectedSegmentCount};
    }
    std::optional<MediaTimeRange> outputRange() const {
        return range;
    }
    bool operator==(const EditorExportScope &) const = default;
};

class EditorExportRequestError : public std::runtime_error {
  public:
    enum class Kind {
        editorSessionMismatch,
        mediaGenerationMismatch,
        sourceSequenceMismatch,
        mediaManifestMismatch,
        missingAssetReference,
        missingAssetFile,
        nonFileAsset,
        assetVersionChanged,
        invalidOutputURL,
        outputCollidesWithInput,
        invalidOutputRange
    };
    explicit EditorExportRequestError(Kind kind,
                                      ExportAssetRole role = ExportAssetRole::screenRecording,
                                      const QString &value = {});
    Kind kind() const {
        return m_kind;
    }
    ExportAssetRole role() const {
        return m_role;
    }
    QString value() const {
        return m_value;
    }
    QString message() const {
        return QString::fromUtf8(what());
    }

  private:
    Kind m_kind;
    ExportAssetRole m_role;
    QString m_value;
};

// One export input frozen to the exact on-disk file generation inspected by
// the editor. Keeping path and version together prevents a path from silently
// resolving to replacement media after the user presses Export.
struct EditorExportAsset {
    QString path;
    EditorMediaFileVersion version;
    static EditorExportAsset fromInput(const EditorMediaInput &);
    // Validates the file and records its current version.
    static EditorExportAsset existing(const QString &path, ExportAssetRole);
    void validateCurrentVersion(ExportAssetRole) const;
    bool operator==(const EditorExportAsset &) const = default;
};

// Every file needed by this particular project snapshot. Muted or hidden
// optional media is intentionally omitted so an irrelevant file change
// cannot invalidate an otherwise deterministic job.
struct EditorExportAssets {
    EditorExportAsset source;
    std::optional<EditorExportAsset> camera, microphone, wallpaper;
    QHash<QString, EditorExportAsset> stickers; // keyed by relative path
    // Called once while building the request and again as the worker starts.
    void validateCurrentVersions() const;
    QStringList inputPaths() const;
    bool operator==(const EditorExportAssets &) const = default;
};

// Immutable value handed across the GUI/worker boundary.
struct EditorExportRequest {
    QString editorSessionID;
    quint64 mediaGeneration = 0;
    RecorderProject project;
    std::shared_ptr<const ProjectTimelineMediaPlan> mediaPlan;
    EditorExportAssets assets;
    QString outputPath;
    ExportOutputKind outputKind = ExportOutputKind::video;
    std::optional<MediaTimeRange> outputRange;
    QString packagePath;
    bool directCopyRaw = false;
};

namespace EditorExportRequestBuilder {
EditorExportRequest make(const QString &editorSessionID, quint64 mediaGeneration,
                         const RecorderProject &project, const EditorPreparedMedia &preparedMedia,
                         const std::optional<QString> &wallpaperPath,
                         const QHash<QString, QString> &stickerPaths, const QString &outputPath,
                         ExportOutputKind outputKind = ExportOutputKind::video,
                         std::optional<MediaTimeRange> outputRange = std::nullopt);
QString makeDefaultOutputPath(const RecorderProject &project, const QString &directory,
                              const QString &preferredProjectName = {},
                              ExportOutputKind outputKind = ExportOutputKind::video,
                              const QDateTime &now = QDateTime::currentDateTime());
// Filename and folder are independent UI choices, sharing the existing
// non-overwriting suffix policy.
QString makeOutputPath(const QString &folder, const QString &baseName, ExportOutputKind);
std::optional<QString> fileNameComponent(const QString &value);
} // namespace EditorExportRequestBuilder

// File-system boundary shared by request validation and final publication.
namespace ExportFileTransaction {
bool collides(const QString &outputPath, const QStringList &inputPaths);
QString makeTemporaryPath(const QString &finalPath);
// Replaces an existing file atomically; throws std::runtime_error.
void promote(const QString &temporaryPath, const QString &finalPath);
} // namespace ExportFileTransaction

enum class ExportStage { preparing, processing, finishing, cancelling };
QString exportStageTitle(ExportStage, bool audioOnly);

// One-second UI telemetry; media workers use the coalesced progress relay.
struct ExportStatus {
    ExportStage stage = ExportStage::preparing;
    double elapsed = 0;
    std::optional<double> remaining;
    double secondsWithoutProgress = 0;
    bool audioOnly = false;
    QString title() const {
        return exportStageTitle(stage, audioOnly);
    }
    QString elapsedLabel() const;
    QString remainingLabel() const;
    static QString durationText(double seconds);
    bool operator==(const ExportStatus &) const = default;
};

class ExportTimeEstimator {
  public:
    struct Estimate {
        std::optional<double> remaining;
        double idle = 0;
    };
    void restart(double elapsed, double progress);
    Estimate sample(double elapsed, double progress);

  private:
    struct Sample {
        double time, progress;
    };
    QVector<Sample> m_samples;
    double m_lastProgress = 0, m_lastAdvance = 0;
};

// Pure state machine for coalescing worker progress without losing the
// newest value; scheduling stays with the relay.
class ExportProgressCoalescer {
  public:
    // True when the caller must schedule one delivery.
    bool submit(double value);
    std::optional<double> takePendingForDelivery();
    void invalidate();
    std::optional<double> latestValue() const {
        return m_latest;
    }
    bool deliveryIsScheduled() const {
        return m_scheduled;
    }
    bool isActive() const {
        return m_active;
    }

  private:
    std::optional<double> m_latest;
    bool m_scheduled = false, m_active = true;
};

// A cut between two retained timeline segments is not a camera-availability
// gap: keep a valid frame until the new slice provides its first one.
namespace ExportCameraCutContinuity {
template <class Frame>
std::optional<Frame> frame(const std::optional<Frame> &previous,
                           const std::optional<Frame> &firstFrameInNextSlice) {
    return firstFrameInNextSlice ? firstFrameInNextSlice : previous;
}
} // namespace ExportCameraCutContinuity

// Detects a stalled media pipeline independently of its possibly blocked
// worker. Reads as well as writes count as progress.
class ExportActivityWatchdog {
  public:
    explicit ExportActivityWatchdog(std::function<void()> onStall, double timeout = 120);
    ~ExportActivityWatchdog();
    void recordProgress();
    void cancel();

  private:
    void run();
    std::function<void()> m_onStall;
    double m_timeout;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::chrono::steady_clock::time_point m_lastProgress;
    bool m_stopped = false;
    std::thread m_thread;
};
} // namespace dogsc
