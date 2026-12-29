// DogSCApp/DirectExportPipeline.swift, ExportLoopingWallpaperVideoReader.swift
// and AudioOnlyExportPipeline.swift on Windows. One export job runs
// synchronously on its worker thread: the output frame grid owns every
// presentation time, each frame is composed by the shared Direct3D 11
// renderer on the export's own device, read back and encoded, and the mixed
// timeline audio is interleaved as the video advances.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "editor/EditorExport.h"
#include "editor/TimelineComposition.h"
#include "export/PreparedVideoCache.h"
#include "platform/windows/CursorAssetLibrary.h"
#include "platform/windows/VideoReader.h"
#include <QTransform>
namespace dogsc {
// Forward-only reader of one composition video track on the output clock,
// the AVAssetReader over an AVMutableComposition track. A new slice seeks
// once; samples inside a slice are read in order.
class ExportCompositionVideoReader {
  public:
    // `holdsAcrossCuts`: keep the previous picture until the next slice's
    // first decoded frame (ExportCameraCutContinuity).
    ExportCompositionVideoReader(const QString &path, TimelineCompositionTrack track,
                                 bool holdsAcrossCuts = false);
    ~ExportCompositionVideoReader();
    // True when a composition slice covers the output time.
    bool covers(double outputTime) const;
    // The newest picture due at `outputTime`, oriented for display; nothing
    // inside a gap or before the first decoded frame.
    std::optional<QImage> frame(double outputTime);
    QSize displaySize() const;
    void setInterruption(std::function<bool()> interrupted);
    std::function<void()> onRead; // watchdog activity

  private:
    struct Picture {
        QImage image;
        double outputTime = 0;
    };
    struct ReaderEntry {
        std::unique_ptr<VideoReader> reader;
        QTransform transform;
    };
    int segmentIndex(double outputTime) const;
    ReaderEntry *readerForPath(const QString &path);
    std::optional<Picture> next();
    QImage oriented(const QImage &) const;
    QString m_defaultPath;
    QHash<QString, std::shared_ptr<ReaderEntry>> m_readers;
    VideoReader *m_reader = nullptr;
    TimelineCompositionTrack m_track;
    QTransform m_transform;
    bool m_holds;
    int m_segment = -1;
    std::optional<QImage> m_current;
    std::optional<Picture> m_pending;
    std::function<bool()> m_interrupted;
};

// The silent wallpaper movie looping against output time.
class ExportLoopingWallpaperVideoReader {
  public:
    explicit ExportLoopingWallpaperVideoReader(const QString &path);
    void setInterruption(std::function<bool()> interrupted);
    std::optional<QImage> frame(double outputTime);

  private:
    VideoReader m_reader;
    QTransform m_transform;
};

struct DirectExportJob {
    RecorderProject project;
    std::shared_ptr<const ProjectTimelineMediaPlan> plan;
    std::optional<TimelineCompositionBundle> composition;
    QString sourcePath;
    std::optional<QString> cameraPath, microphonePath;
    std::optional<QImage> wallpaperImage;
    std::optional<QString> wallpaperVideoPath;
    QHash<QString, QImage> stickerImages;
    QHash<QString, QString> stickerPaths;
    QHash<QString, CursorRenderSource> cursorSources;
    QSize canvasSize;
    int frameRate = 60;
    std::optional<MediaTimeRange> outputRange;
    std::optional<NormalizedCrop> cameraContentCrop;
    QString outputPath;
    QString packagePath;
    bool enableSpanCache = false;
    QString spanCacheDirectory;
    qint64 spanCacheMaxBytes = 2048LL * 1024 * 1024;
    ExportSpanCacheStats *spanCacheStats = nullptr;
};
struct ExportCallbacks {
    std::function<void(double)> progress;
    std::function<void(ExportStage)> stage;
    std::function<bool()> cancelled;
    std::function<void(int cachedSpanHits, int totalSpans)> cacheReuse;
};

namespace DirectExportPipeline {
// True when the job requires zero cuts, visual transforms, overlays, audio
// remixes, or codec/geometry changes and can bypass re-encoding losslessly.
bool canFastCopy(const DirectExportJob &);
// Copies a raw MP4 source file to `outputPath` in chunks and relocates the
// moov box for fast-start playback, without decoding or re-encoding.
void copyRawSource(const QString &sourcePath, const QString &outputPath,
                   const ExportCallbacks &callbacks = {});
// Throws ExportError (cancellation is ExportError::Kind::cancelled).
void run(const DirectExportJob &, const ExportCallbacks &, double watchdogTimeout = 120);
} // namespace DirectExportPipeline

// The same cut, retimed and per-segment mixed audio heard in the editor,
// encoded without starting the video renderer.
namespace AudioOnlyExportPipeline {
void run(const DirectExportJob &, const ExportCallbacks &);
} // namespace AudioOnlyExportPipeline
} // namespace dogsc
