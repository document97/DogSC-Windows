#include "VideoExporter.h"
#include "core/ExportPolicy.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include "platform/windows/WallpaperImageLoading.h"
#include <QFile>
#include <QFileInfo>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <winrt/base.h>
namespace dogsc {
namespace {
QString formatWinrtError(const winrt::hresult_error &e) {
    const auto msg = QString::fromWCharArray(e.message().c_str()).trimmed();
    const auto code = QStringLiteral("0x%1").arg(static_cast<quint32>(e.code().value), 8, 16,
                                                 QLatin1Char('0'));
    return msg.isEmpty() ? QStringLiteral("Windows API error (%1)").arg(code)
                         : QStringLiteral("%1 (%2)").arg(msg, code);
}
// Media access and the D3D11 device belong to the worker's own apartment.
struct WorkerApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~WorkerApartment() {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};
// beginActivity(.userInitiated): an export keeps the system awake.
struct KeepSystemAwake {
    KeepSystemAwake() {
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    }
    ~KeepSystemAwake() {
        SetThreadExecutionState(ES_CONTINUOUS);
    }
};

void validateRequiredFile(const QString &path, ExportAssetRole role) {
    if (path.isEmpty() || path.contains("://"))
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path, "素材不是本地文件。");
    const QFileInfo info(path);
    if (!info.exists())
        throw ExportError(ExportError::Kind::missingAssetFile, role, {}, path);
    if (info.isDir())
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path, "素材路径指向文件夹。");
}
MediaFileProbe probeFile(const QString &path, ExportAssetRole role) {
    try {
        return MediaAnalyzer::probe(path);
    } catch (const winrt::hresult_error &error) {
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path,
                          formatWinrtError(error));
    } catch (const std::exception &error) {
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path,
                          QString::fromUtf8(error.what()));
    } catch (...) {
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path,
                          QStringLiteral("读取素材时发生未知错误。"));
    }
}
bool usableRange(const std::optional<MediaTimeRange> &range) {
    return range && std::isfinite(range->start) && std::isfinite(range->duration) &&
           range->duration > 0;
}
MediaTrackProbe loadRequiredVideo(const QString &path, ExportAssetRole role) {
    validateRequiredFile(path, role);
    const auto probe = probeFile(path, role);
    if (!probe.video)
        throw ExportError(ExportError::Kind::missingMediaTrack, role, ExportMediaKind::video);
    const auto size = probe.video->displaySize;
    if (!size || !std::isfinite(size->width()) || !std::isfinite(size->height()) ||
        size->width() <= 0 || size->height() <= 0)
        throw ExportError(ExportError::Kind::invalidVideoGeometry, role);
    if (!usableRange(probe.video->timeRange))
        throw ExportError(ExportError::Kind::unusableMediaRange, role);
    return *probe.video;
}
MediaTrackProbe loadRequiredAudio(const QString &path, ExportAssetRole role) {
    validateRequiredFile(path, role);
    const auto probe = probeFile(path, role);
    if (!probe.audio)
        throw ExportError(ExportError::Kind::missingMediaTrack, role, ExportMediaKind::audio);
    if (!usableRange(probe.audio->timeRange))
        throw ExportError(ExportError::Kind::unusableMediaRange, role);
    return *probe.audio;
}
QImage loadRequiredImage(const QString &path, ExportAssetRole role) {
    validateRequiredFile(path, role);
    auto image = WallpaperFullImageLoader::decode(path);
    if (image.isNull())
        throw ExportError(ExportError::Kind::unreadableAsset, role, {}, path, "文件不是可解码的图片。");
    return image;
}
} // namespace

struct VideoExporter::Job {
    quint64 id = 0;
    std::atomic_bool cancelled = false;
    std::mutex mutex;
    ExportProgressCoalescer progress;
};

VideoExporter::VideoExporter(QObject *parent) : QObject(parent) {
    m_statusTimer.setInterval(1000);
    connect(&m_statusTimer, &QTimer::timeout, this, [this] {
        if (m_isExporting) {
            refreshStatus();
            emit changed();
        }
    });
}

VideoExporter::~VideoExporter() {
    if (m_job)
        m_job->cancelled = true;
    if (m_worker.joinable())
        m_worker.join();
}

void VideoExporter::startExport(const EditorExportRequest &request) {
    if (m_isExporting)
        return;
    if (m_worker.joinable())
        m_worker.join();
    m_isExporting = true;
    m_progress = 0;
    m_cachedSpanHits = 0;
    m_totalSpans = 0;
    m_lastExportPath.clear();
    m_errorMessage.clear();
    m_status = ExportStatus{};
    m_status.audioOnly = request.outputKind == ExportOutputKind::audio;
    m_estimator = ExportTimeEstimator{};
    m_started.start();
    m_statusTimer.start();
    auto job = std::make_shared<Job>();
    job->id = ++m_jobId;
    m_job = job;
    // Cursor artwork is resolved on the GUI thread, like the original.
    QHash<QString, CursorRenderSource> cursorSources;
    for (const auto &asset : CursorAssetLibrary::renderAssets())
        if (asset.id != QStringLiteral("system.automatic"))
            if (auto source = asset.renderSource())
                cursorSources.insert(asset.id, std::move(*source));
    emit changed();

    m_worker = std::thread([this, job, request, cursorSources] {
        WorkerApartment apartment;
        KeepSystemAwake awake;
        ExportCallbacks callbacks;
        callbacks.cancelled = [job] { return job->cancelled.load(); };
        callbacks.progress = [this, job](double value) {
            bool schedule;
            {
                std::lock_guard lock(job->mutex);
                schedule = job->progress.submit(value);
            }
            // At most ~15 deliveries a second; the newest value wins.
            if (schedule)
                QMetaObject::invokeMethod(
                    this,
                    [this, job] {
                        QTimer::singleShot(66, this, [this, job] {
                            if (job != m_job)
                                return;
                            deliverProgress();
                        });
                    },
                    Qt::QueuedConnection);
        };
        callbacks.stage = [this, job](ExportStage stage) {
            QMetaObject::invokeMethod(
                this,
                [this, job, stage] {
                    if (job == m_job && m_isExporting)
                        setStage(stage);
                },
                Qt::QueuedConnection);
        };
        callbacks.cacheReuse = [this, job](int hits, int total) {
            QMetaObject::invokeMethod(
                this,
                [this, job, hits, total] {
                    if (job == m_job && m_isExporting) {
                        m_cachedSpanHits = std::max(0, hits);
                        m_totalSpans = std::max(0, total);
                        emit changed();
                    }
                },
                Qt::QueuedConnection);
        };
        bool succeeded = false;
        QString error;
        try {
            performExport(request, cursorSources, callbacks);
            succeeded = true;
        } catch (const ExportError &e) {
            if (e.kind() != ExportError::Kind::cancelled && !job->cancelled)
                error = e.message();
        } catch (const winrt::hresult_error &e) {
            if (!job->cancelled)
                error = formatWinrtError(e);
        } catch (const std::exception &e) {
            if (!job->cancelled)
                error = QString::fromUtf8(e.what());
        } catch (...) {
            if (!job->cancelled)
                error = QStringLiteral("导出过程中发生未知错误。");
        }
        const auto path = request.outputPath;
        const auto id = job->id;
        QMetaObject::invokeMethod(
            this, [this, id, succeeded, error, path] { complete(id, succeeded, error, path); },
            Qt::QueuedConnection);
    });
}

void VideoExporter::complete(quint64 jobId, bool succeeded, const QString &error,
                             const QString &outputPath) {
    if (!m_job || m_job->id != jobId)
        return;
    {
        std::lock_guard lock(m_job->mutex);
        m_job->progress.invalidate();
    }
    if (m_worker.joinable())
        m_worker.join();
    if (succeeded) {
        m_progress = 1;
        m_lastExportPath = outputPath;
        if (m_completionSound)
            m_completionSound();
    } else {
        m_errorMessage = error;
    }
    refreshStatus();
    m_statusTimer.stop();
    m_job.reset();
    m_isExporting = false;
    emit changed();
    emit finished();
}

void VideoExporter::deliverProgress() {
    if (!m_job || !m_isExporting)
        return;
    std::optional<double> value;
    {
        std::lock_guard lock(m_job->mutex);
        value = m_job->progress.takePendingForDelivery();
    }
    if (!value)
        return;
    m_progress = std::max(m_progress, *value);
    emit changed();
}

void VideoExporter::cancelExport() {
    if (!m_isExporting || !m_job)
        return;
    setStage(ExportStage::cancelling);
    m_job->cancelled = true;
}

void VideoExporter::setStage(ExportStage stage) {
    if (int(stage) <= int(m_status.stage))
        return;
    m_status.stage = stage;
    m_estimator.restart(m_started.elapsed() / 1000.0, m_progress);
    refreshStatus();
    emit changed();
}

void VideoExporter::refreshStatus() {
    const double elapsed = std::max(m_started.isValid() ? m_started.elapsed() / 1000.0 : 0, 0.0);
    const auto estimate = m_estimator.sample(elapsed, m_progress);
    m_status.elapsed = elapsed;
    m_status.secondsWithoutProgress = estimate.idle;
    m_status.remaining =
        m_status.stage == ExportStage::processing ? estimate.remaining : std::nullopt;
}

void VideoExporter::resetResultForNewEditorSession() {
    if (m_isExporting)
        return;
    m_progress = 0;
    m_lastExportPath.clear();
    m_errorMessage.clear();
    m_status = ExportStatus{};
    emit changed();
}

void VideoExporter::performExport(const EditorExportRequest &request,
                                  const QHash<QString, CursorRenderSource> &cursorSources,
                                  const ExportCallbacks &callbacks) {
    // The request builder checked these versions on the GUI thread. Check
    // again before opening worker-owned media so a replacement in the
    // scheduling gap cannot produce a mixed-generation export.
    request.assets.validateCurrentVersions();
    const auto &project = request.project;
    if (!project.media || !request.mediaPlan)
        throw ExportError(ExportError::Kind::missingAssetReference, ExportAssetRole::screenRecording);
    const bool video = request.outputKind == ExportOutputKind::video;
    if (request.directCopyRaw && video) {
        loadRequiredVideo(request.assets.source.path, ExportAssetRole::screenRecording);
        const auto finalPath = request.outputPath;
        const auto tempPath = ExportFileTransaction::makeTemporaryPath(finalPath);
        try {
            if (callbacks.cancelled && callbacks.cancelled())
                throw ExportError(ExportError::Kind::cancelled);
            if (callbacks.stage)
                callbacks.stage(ExportStage::processing);
            DirectExportPipeline::copyRawSource(request.assets.source.path, tempPath, callbacks);
        } catch (...) {
            QFile::remove(tempPath);
            throw;
        }
        if (callbacks.stage)
            callbacks.stage(ExportStage::finishing);
        try {
            if (callbacks.cancelled && callbacks.cancelled())
                throw ExportError(ExportError::Kind::cancelled);
            ExportFileTransaction::promote(tempPath, finalPath);
        } catch (const ExportError &) {
            QFile::remove(tempPath);
            throw;
        } catch (const std::exception &error) {
            QFile::remove(tempPath);
            throw ExportError::failed(
                QString("写入最终文件失败：%1").arg(QString::fromUtf8(error.what())));
        }
        return;
    }
    const RequiredProjectMedia required(project);

    DirectExportJob job;
    job.project = project;
    job.plan = request.mediaPlan;
    job.sourcePath = request.assets.source.path;
    job.frameRate = project.exportSettings.frameRate;
    job.outputRange = request.outputRange;
    job.cursorSources = cursorSources;
    job.packagePath = request.packagePath;

    const auto source = loadRequiredVideo(job.sourcePath, ExportAssetRole::screenRecording);
    const QSizeF displayed = *source.displaySize;
    const auto crop = project.canvas.crop.clamped();
    const double sourceAspectRatio =
        displayed.width() / std::max(displayed.height(), 1.0) * crop.width / crop.height;
    const QSize requestedCanvas = project.canvas.pixelDimensions(
        project.exportSettings.resolution, sourceAspectRatio,
        QSize(std::max(int(std::lround(displayed.width())), 2),
              std::max(int(std::lround(displayed.height())), 2)));
    job.canvasSize = project.exportSettings.outputDimensions(requestedCanvas);

    // The file inventory is authoritative in post-production; a video-only
    // screen recording stays exportable.
    std::optional<MediaTimeRange> systemAudioRange;
    if (required.systemAudio) {
        const auto probe = probeFile(job.sourcePath, ExportAssetRole::screenRecording);
        if (probe.audio && usableRange(probe.audio->timeRange))
            systemAudioRange = probe.audio->timeRange;
    }
    std::optional<MediaTimeRange> cameraRange, microphoneRange;
    if (video && required.cameraVideo) {
        if (!request.assets.camera)
            throw ExportError(ExportError::Kind::missingAssetReference,
                              ExportAssetRole::cameraRecording);
        job.cameraPath = request.assets.camera->path;
        cameraRange = loadRequiredVideo(*job.cameraPath, ExportAssetRole::cameraRecording).timeRange;
    }
    if (required.microphoneAudio) {
        if (!request.assets.microphone)
            throw ExportError(ExportError::Kind::missingAssetReference,
                              ExportAssetRole::microphoneRecording);
        job.microphonePath = request.assets.microphone->path;
        microphoneRange =
            loadRequiredAudio(*job.microphonePath, ExportAssetRole::microphoneRecording).timeRange;
    }
    if (video && required.backgroundImage) {
        if (!request.assets.wallpaper)
            throw ExportError(ExportError::Kind::missingAssetReference, ExportAssetRole::wallpaper);
        job.wallpaperImage = loadRequiredImage(request.assets.wallpaper->path,
                                               ExportAssetRole::wallpaper);
    }
    if (video && required.backgroundVideo) {
        if (!request.assets.wallpaper)
            throw ExportError(ExportError::Kind::missingAssetReference, ExportAssetRole::wallpaper);
        loadRequiredVideo(request.assets.wallpaper->path, ExportAssetRole::wallpaper);
        job.wallpaperVideoPath = request.assets.wallpaper->path;
    }
    if (video)
        for (auto it = request.assets.stickers.cbegin(); it != request.assets.stickers.cend(); ++it) {
            job.stickerImages.insert(it.key(), loadRequiredImage(it->path, ExportAssetRole::sticker));
            job.stickerPaths.insert(it.key(), it->path);
        }

    const auto &plan = *request.mediaPlan;
    const bool hasTimelineCuts =
        project.timeline.sourceSequence.segments.has_value() || request.outputRange.has_value();
    if (video && required.cameraVideo && (!plan.camera || plan.camera->playableDuration() <= 0)) {
        if (!hasTimelineCuts)
            throw ExportError(ExportError::Kind::unusableMediaRange,
                              ExportAssetRole::cameraRecording);
        // Cutting out the portion overlapping the camera leaves a valid screen-only edit.
        job.cameraPath.reset();
        cameraRange.reset();
    }
    if (required.microphoneAudio &&
        (!plan.microphone || plan.microphone->playableDuration() <= 0)) {
        if (!hasTimelineCuts)
            throw ExportError(ExportError::Kind::unusableMediaRange,
                              ExportAssetRole::microphoneRecording);
        job.microphonePath.reset();
        microphoneRange.reset();
    }
    try {
        job.composition = buildTimelineComposition(plan, *source.timeRange, systemAudioRange,
                                                   cameraRange, microphoneRange);
    } catch (const std::exception &error) {
        throw ExportError::failed(QString::fromUtf8(error.what()));
    }
    // 与编辑预览一致：摄像头素材带黑边时统一裁掉。
    if (job.cameraPath)
        job.cameraContentCrop = CameraLetterboxAnalysisCache::shared().value(*job.cameraPath);

    // Write to a sibling temporary file and promote it only after the
    // writer completes, so a failure or cancellation never truncates or
    // destroys a pre-existing file at the target path.
    const auto finalPath = request.outputPath;
    job.outputPath = ExportFileTransaction::makeTemporaryPath(finalPath);
    try {
        if (callbacks.cancelled && callbacks.cancelled())
            throw ExportError(ExportError::Kind::cancelled);
        if (callbacks.stage)
            callbacks.stage(ExportStage::processing);
        if (video)
            DirectExportPipeline::run(job, callbacks);
        else
            AudioOnlyExportPipeline::run(job, callbacks);
    } catch (...) {
        QFile::remove(job.outputPath);
        throw;
    }
    if (callbacks.stage)
        callbacks.stage(ExportStage::finishing);
    try {
        if (callbacks.cancelled && callbacks.cancelled())
            throw ExportError(ExportError::Kind::cancelled);
        ExportFileTransaction::promote(job.outputPath, finalPath);
    } catch (const ExportError &) {
        QFile::remove(job.outputPath);
        throw;
    } catch (const std::exception &error) {
        QFile::remove(job.outputPath);
        throw ExportError::failed(
            QString("写入最终文件失败：%1").arg(QString::fromUtf8(error.what())));
    }
}
} // namespace dogsc
