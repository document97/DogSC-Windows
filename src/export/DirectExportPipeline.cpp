#include "DirectExportPipeline.h"
#include "core/CameraBeauty.h"
#include "core/CameraLetterbox.h"
#include "core/IsoMediaTracks.h"
#include "core/Timeline.h"
#include "editor/PreviewPlaybackEvaluation.h"
#include "editor/TimelineAudio.h"
#include "platform/windows/ExportMediaWriter.h"
#include "platform/windows/MediaAnalyzer.h"
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/TimelinePreviewMedia.h"
#include "render/SharedFrameRenderer.h"
#include "storage/ProjectMediaExchange.h"
#include <atomic>
#include <cmath>
namespace dogsc {
namespace {
QTransform preferredTransform(const QString &path) {
    const auto probe = MediaAnalyzer::probe(path);
    if (!probe.video)
        return {};
    const auto &m = probe.video->transform;
    return QTransform(m[0], m[1], m[2], m[3], 0, 0);
}
QImage orientedImage(const QImage &image, const QTransform &transform) {
    return transform.isIdentity() ? image : image.transformed(transform, Qt::SmoothTransformation);
}
constexpr double sampleTolerance = 0.000001;
constexpr int audioChunkFrames = 4800;
qint64 hundredNanoseconds(double seconds) {
    return qint64(std::llround(seconds * 10000000.0));
}
double renderDuration(const DirectExportJob &job) {
    return job.outputRange ? job.outputRange->duration : job.plan->primary.outputDuration();
}

// The mixed system audio and microphone on the output clock, starting at the
// export range; nothing when the composition carries no audio track.
std::unique_ptr<TimelineAudioMixRenderer> makeAudioMix(const DirectExportJob &job) {
    if (!job.composition)
        return nullptr;
    constexpr int rate = ExportAudioFormat::sampleRate, channels = ExportAudioFormat::channels;
    const auto overrideFactory = [](const QString &overridePath) -> std::unique_ptr<AudioSampleSource> {
        return std::make_unique<MediaFoundationAudioSource>(overridePath, rate, channels);
    };
    const auto track = [&](const std::optional<TimelineCompositionTrack> &composition,
                           const std::optional<QString> &path,
                           ExportAssetRole role) -> std::unique_ptr<TimelineAudioTrackRenderer> {
        if (!composition || !path)
            return nullptr;
        try {
            return std::make_unique<TimelineAudioTrackRenderer>(
                *composition, std::make_unique<MediaFoundationAudioSource>(*path, rate, channels),
                rate, channels, overrideFactory);
        } catch (const std::exception &) {
            throw ExportError(ExportError::Kind::cannotReadMediaTrack, role, ExportMediaKind::audio);
        }
    };
    auto system = track(job.composition->systemAudio, job.sourcePath,
                        ExportAssetRole::screenRecording);
    auto microphone = track(job.composition->microphone, job.microphonePath,
                            ExportAssetRole::microphoneRecording);
    const MicrophoneAudioAnalysis micAnalysis =
        (job.composition->microphone && job.microphonePath)
            ? MicrophoneLoudnessCache::shared().analysis(*job.microphonePath)
            : MicrophoneAudioAnalysis{};
    const float micGain = micAnalysis.calibrationGain;
    QVector<std::pair<double, double>> speechRanges;
    if (job.composition->microphone && !micAnalysis.speechRanges.isEmpty()) {
        speechRanges.append(TimelineAudioMixRenderer::mapSourceRangesToTrack(
            micAnalysis.speechRanges, *job.composition->microphone));
    }
    std::vector<TimelineAudioClipTrack> extraClips;
    for (const auto &clip : job.project.timeline.audioClips) {
        if (clip.isMuted || clip.volume <= 1e-6 || clip.timing.duration <= 0)
            continue;
        const QString resolved =
            ProjectMediaExchange::resolvePackageMediaPath(job.packagePath, clip.sourcePath);
        try {
            float clipGain = 1.0f;
            if (clip.videoOrigin && clip.videoOrigin->normalizesAsVoice) {
                const auto clipAnalysis = MicrophoneLoudnessCache::shared().analysis(resolved);
                clipGain = clipAnalysis.calibrationGain;
                const double scale = std::max(clip.playbackRate, 0.1);
                const double srcEnd = clip.sourceStart + clip.timing.duration * scale;
                for (const auto &r : clipAnalysis.speechRanges) {
                    const double lo = std::max(r.first, clip.sourceStart);
                    const double hi = std::min(r.second, srcEnd);
                    if (hi > lo) {
                        speechRanges.push_back(
                            {clip.timing.startTime + (lo - clip.sourceStart) / scale,
                             clip.timing.startTime + (hi - clip.sourceStart) / scale});
                    }
                }
            }
            extraClips.push_back({clip,
                                  std::make_unique<MediaFoundationAudioSource>(resolved, rate, channels),
                                  clipGain});
        } catch (const std::exception &) {
            // Skip unreadable optional audio clips rather than aborting unrelated video export.
        }
    }
    if (!system && !microphone && extraClips.empty())
        return nullptr;
    auto mixer = std::make_unique<TimelineAudioMixRenderer>(rate, channels);
    mixer->setTracks(std::move(system), std::move(microphone));
    mixer->setAudioClips(std::move(extraClips));
    for (const auto &cue : job.project.timeline.subtitleCues)
        if (cue.timing.duration > 0)
            speechRanges.push_back({cue.timing.startTime, cue.timing.endTime()});
    mixer->setSpeechRanges(std::move(speechRanges));
    mixer->setMicrophoneCalibrationGain(micGain);
    mixer->setMix(timelineAudioMix(*job.composition, job.plan->timeline, job.project.audio,
                                   job.project.timeline.primarySegmentAudioOverrides));
    mixer->seek(job.outputRange ? job.outputRange->start : 0);
    return mixer;
}

// shouldOptimizeForNetworkUse: the movie header leads the finished file.
void optimizeForNetworkUse(const QString &path) {
    try {
        relocateIsoMovieHeader(path);
    } catch (const std::exception &error) {
        throw ExportError::failed(QString::fromUtf8(error.what()));
    }
}

// Writes rendered mix frames up to `targetFrames` on the file clock.
struct AudioCursor {
    TimelineAudioMixRenderer &mixer;
    ExportMediaWriter &writer;
    qint64 written = 0;
    std::vector<float> buffer = std::vector<float>(size_t(audioChunkFrames) * 2);
    void advance(qint64 targetFrames, const std::function<void()> &activity) {
        while (written < targetFrames) {
            const int frames = int(std::min<qint64>(audioChunkFrames, targetFrames - written));
            mixer.render(buffer.data(), frames);
            writer.appendAudio(buffer.data(), frames,
                               written * 10000000 / ExportAudioFormat::sampleRate);
            written += frames;
            activity();
        }
    }
};
} // namespace

// MARK: - Composition video reader

ExportCompositionVideoReader::ExportCompositionVideoReader(const QString &path,
                                                           TimelineCompositionTrack track,
                                                           bool holdsAcrossCuts)
    : m_defaultPath(path), m_track(std::move(track)), m_holds(holdsAcrossCuts) {
    auto *entry = readerForPath(path);
    m_reader = entry->reader.get();
    m_transform = entry->transform;
}
ExportCompositionVideoReader::~ExportCompositionVideoReader() = default;

ExportCompositionVideoReader::ReaderEntry *
ExportCompositionVideoReader::readerForPath(const QString &path) {
    const QString key = path.isEmpty() ? m_defaultPath : path;
    if (const auto it = m_readers.constFind(key); it != m_readers.cend())
        return it.value().get();
    auto entry = std::make_shared<ReaderEntry>();
    entry->transform = preferredTransform(key);
    entry->reader = std::make_unique<VideoReader>(key);
    auto *raw = entry.get();
    m_readers.insert(key, std::move(entry));
    return raw;
}

int ExportCompositionVideoReader::segmentIndex(double outputTime) const {
    const auto &segments = m_track.segments();
    for (int index = 0; index < segments.size(); ++index)
        if (outputTime >= segments[index].outputStart - 1e-9 &&
            outputTime < segments[index].outputStart + segments[index].outputDuration)
            return index;
    return -1;
}
bool ExportCompositionVideoReader::covers(double outputTime) const {
    return segmentIndex(outputTime) >= 0;
}
QSize ExportCompositionVideoReader::displaySize() const {
    const auto size = m_transform.mapRect(QRectF(QPointF(), QSizeF(m_reader->size()))).size();
    return QSize(qRound(std::abs(size.width())), qRound(std::abs(size.height())));
}
QImage ExportCompositionVideoReader::oriented(const QImage &image) const {
    return orientedImage(image, m_transform);
}
std::optional<ExportCompositionVideoReader::Picture> ExportCompositionVideoReader::next() {
    const auto decoded = m_reader->nextFrame();
    if (!decoded)
        return std::nullopt;
    if (onRead)
        onRead();
    const auto &segment = m_track.segments()[m_segment];
    const double fileTime = decoded->presentationTime100ns / 1e7;
    // The slice's inserted range ended: hold its last picture.
    if (fileTime >= segment.sourceStart + segment.sourceDuration - sampleTolerance)
        return std::nullopt;
    return Picture{decoded->image, segment.outputStart + (fileTime - segment.sourceStart) /
                                                             segment.sourceTimeScale};
}
std::optional<QImage> ExportCompositionVideoReader::frame(double outputTime) {
    const int index = segmentIndex(outputTime);
    if (index < 0) {
        // A real availability gap clears the layer.
        m_segment = -1;
        m_current.reset();
        m_pending.reset();
        return std::nullopt;
    }
    if (index != m_segment) {
        const auto previous = m_current;
        m_segment = index;
        m_pending.reset();
        const auto &seg = m_track.segments()[index];
        auto *entry = readerForPath(seg.sourcePathOverride);
        m_reader = entry->reader.get();
        m_transform = entry->transform;
        std::optional<QImage> first;
        if (const auto fileTime = m_track.sourceTime(outputTime)) {
            const double end = std::max(m_reader->duration() - 1e-4, 0.0);
            if (const auto decoded = m_reader->frameAt(std::clamp(*fileTime, 0.0, end))) {
                if (onRead)
                    onRead();
                first = oriented(decoded->image);
                m_pending = next();
            }
        }
        m_current = m_holds ? ExportCameraCutContinuity::frame(previous, first) : first;
    }
    bool advanced = false;
    QImage raw;
    while (m_pending && m_pending->outputTime <= outputTime + sampleTolerance) {
        raw = std::move(m_pending->image);
        advanced = true;
        m_pending = next();
    }
    if (advanced)
        m_current = oriented(raw);
    return m_current;
}

ExportLoopingWallpaperVideoReader::ExportLoopingWallpaperVideoReader(const QString &path)
    : m_reader(path), m_transform(preferredTransform(path)) {
    if (!(m_reader.duration() > 0) || !std::isfinite(m_reader.duration()))
        throw ExportError(ExportError::Kind::unusableMediaRange, ExportAssetRole::wallpaper);
}
std::optional<QImage> ExportLoopingWallpaperVideoReader::frame(double outputTime) {
    const auto decoded = m_reader.loopingFrameAt(outputTime);
    if (!decoded)
        return std::nullopt;
    return orientedImage(decoded->image, m_transform);
}

// MARK: - Video pipeline

namespace DirectExportPipeline {
void run(const DirectExportJob &job, const ExportCallbacks &callbacks, double watchdogTimeout) {
    if (!job.plan || !job.composition)
        throw ExportError::failed("缺少成片时间线");
    const double duration = renderDuration(job);
    const double offset = job.outputRange ? job.outputRange->start : 0;
    const double projectDuration = job.plan->primary.outputDuration();
    std::optional<OutputFrameSchedule> schedule;
    try {
        schedule.emplace(duration, job.frameRate);
    } catch (const std::exception &error) {
        throw ExportError::failed(QString::fromUtf8(error.what()));
    }
    const qint64 totalFrames = schedule->count();

    std::atomic_bool stalled = false;
    std::optional<ExportActivityWatchdog> watchdog;
    watchdog.emplace([&] { stalled = true; }, watchdogTimeout);
    const auto activity = [&] { watchdog->recordProgress(); };
    const auto checkStop = [&] {
        if (stalled)
            throw ExportError::failed("媒体处理已超过 120 秒没有进展，导出已停止。请重试导出。");
        if (callbacks.cancelled && callbacks.cancelled())
            throw ExportError(ExportError::Kind::cancelled);
    };

    std::unique_ptr<ExportCompositionVideoReader> screen, camera;
    try {
        screen = std::make_unique<ExportCompositionVideoReader>(job.sourcePath,
                                                                job.composition->primaryVideo);
    } catch (const std::exception &) {
        throw ExportError(ExportError::Kind::cannotReadMediaTrack, ExportAssetRole::screenRecording,
                          ExportMediaKind::video);
    }
    screen->onRead = activity;
    if (job.composition->camera && job.cameraPath) {
        try {
            camera = std::make_unique<ExportCompositionVideoReader>(
                *job.cameraPath, *job.composition->camera, true);
        } catch (const std::exception &) {
            throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                              ExportAssetRole::cameraRecording, ExportMediaKind::video);
        }
        camera->onRead = activity;
    }
    std::optional<ExportLoopingWallpaperVideoReader> wallpaperVideo;
    if (job.wallpaperVideoPath) {
        try {
            wallpaperVideo.emplace(*job.wallpaperVideoPath);
        } catch (const ExportError &) {
            throw;
        } catch (const std::exception &) {
            throw ExportError(ExportError::Kind::cannotReadMediaTrack, ExportAssetRole::wallpaper,
                              ExportMediaKind::video);
        }
    }
    auto mixer = makeAudioMix(job);

    const int width = job.canvasSize.width(), height = job.canvasSize.height();
    const auto codec = job.project.exportSettings.resolvedVideoCodec();
    const auto quality = job.project.exportSettings.resolvedQuality();
    ExportMediaWriter writer(
        job.outputPath,
        ExportVideoFormat{job.canvasSize, job.frameRate,
                          exportDeliveryVideoBitrate(width, height, job.frameRate, codec, quality),
                          codec},
        mixer ? std::optional(ExportAudioFormat{}) : std::nullopt);
    std::optional<AudioCursor> audio;
    if (mixer)
        audio.emplace(AudioCursor{*mixer, writer});
    const qint64 totalAudioFrames = std::llround(duration * ExportAudioFormat::sampleRate);

    D3D11ImagePipeline gpu;
    SharedFrameRenderer renderer(gpu);
    EditorCanvasPlaybackTrackCache trackCache(job.project);
    const auto tracks = trackCache.tracks(job.project, projectDuration);
    QHash<QString, CursorAssetMetrics> metricsByAssetId;
    for (auto it = job.cursorSources.cbegin(); it != job.cursorSources.cend(); ++it)
        metricsByAssetId.insert(it.key(), it->metrics);
    const auto styleCursor = job.cursorSources.constFind(job.project.cursorStyle.assetId);

    // Time-invariant resources live for the whole job.
    std::optional<GpuImage> wallpaperImage;
    if (job.wallpaperImage)
        wallpaperImage = gpu.upload(*job.wallpaperImage);
    QHash<QString, GpuImage> stickers;
    for (auto it = job.stickerImages.cbegin(); it != job.stickerImages.cend(); ++it)
        stickers.insert(it.key(), gpu.upload(*it));
    QHash<QString, std::shared_ptr<VideoReader>> overlayVideoReaders;
    QHash<QString, QTransform> overlayVideoTransforms;
    QString cursorAssetId;
    std::optional<GpuImage> cursorImage;
    struct PreparedBackground {
        FrameBackgroundScene scene;
        GpuImage image;
    };
    std::optional<PreparedBackground> prepared;

    const int progressInterval = std::max(job.frameRate / 10, 1);
    for (qint64 index = 0; index < totalFrames; ++index) {
        checkStop();
        const auto timestamp = *schedule->frame(index);
        const double outputTime = double(timestamp.value) / timestamp.timescale;
        const double target = offset + outputTime;
        if (!screen->covers(target))
            throw ExportError::failed("成片时间没有对应的主录屏片段");
        auto screenImage = screen->frame(target);
        if (!screenImage)
            throw ExportError::failed("没有读到可渲染的视频帧");
        std::optional<QImage> cameraImage = camera ? camera->frame(target) : std::nullopt;
        if (cameraImage && job.cameraContentCrop)
            // 与编辑预览一致：带黑边的摄像头素材按内容区裁剪。
            cameraImage = cameraImage->copy(
                CameraLetterboxAnalysis::pixelCropRect(cameraImage->size(), *job.cameraContentCrop)
                    .toAlignedRect());
        if (job.project.camera.beauty.isEnabled()) {
            if (cameraImage)
                cameraImage = applyCameraBeauty(*cameraImage, job.project.camera.beauty);
            else if (job.project.capture.source == CaptureSource::cameraOnly)
                screenImage = applyCameraBeauty(*screenImage, job.project.camera.beauty);
        }

        FrameSceneRequest request;
        request.time = target;
        request.canvasSize = QSizeF(job.canvasSize);
        request.sourceAspectRatio = double(screenImage->width()) / std::max(screenImage->height(), 1);
        if (cameraImage)
            request.cameraSourceSize = QSizeF(cameraImage->size());
        request.pointerTrack = &job.plan->pointer;
        if (styleCursor != job.cursorSources.cend())
            request.cursorMetrics = styleCursor->metrics;
        request.cursorMetricsByAssetId = metricsByAssetId;
        request.zoomTrack = &tracks->zoom;
        request.screenMotionTrack = &tracks->screenMotion;
        request.cameraMotionTrack = &tracks->cameraMotion;
        request.stickerTrack = &tracks->stickers;
        const auto plan = evaluateFrameRenderPlan(
            job.project, request, projectDuration, job.frameRate,
            job.plan->camera ? &*job.plan->camera : nullptr);

        gpu.beginFrame();
        SharedFrameRenderResources resources;
        resources.screen =
            gpu.uploadFrame(screenImage->convertToFormat(QImage::Format_ARGB32_Premultiplied));
        if (cameraImage)
            resources.camera = gpu.uploadFrame(*cameraImage);
        if (wallpaperVideo) {
            if (const auto frame = wallpaperVideo->frame(target))
                resources.wallpaper = gpu.uploadFrame(*frame);
            activity();
        } else {
            resources.wallpaper = wallpaperImage;
        }
        if (plan.scene.cursor) {
            if (plan.scene.cursor->assetId != cursorAssetId) {
                cursorAssetId = plan.scene.cursor->assetId;
                const auto source = job.cursorSources.constFind(cursorAssetId);
                cursorImage = source != job.cursorSources.cend()
                                  ? std::optional(gpu.upload(source->image))
                                  : std::nullopt;
            }
            resources.cursor = cursorImage;
        }
        resources.stickers = stickers;
        for (const auto &vo : plan.scene.videoOverlays) {
            const QString resolved =
                ProjectMediaExchange::resolvePackageMediaPath(job.packagePath, vo.sourcePath);
            auto reader = overlayVideoReaders.value(resolved);
            if (!reader) {
                try {
                    reader = std::make_shared<VideoReader>(resolved);
                    overlayVideoReaders.insert(resolved, reader);
                    overlayVideoTransforms.insert(resolved, preferredTransform(resolved));
                } catch (...) {
                    continue;
                }
            }
            const double end = std::max(reader->duration() - 1e-4, 0.0);
            if (const auto decoded = reader->frameAt(std::clamp(vo.sourceTime, 0.0, end))) {
                const QImage img = orientedImage(decoded->image, overlayVideoTransforms.value(resolved));
                resources.videoOverlays.insert(
                    vo.id, gpu.uploadFrame(img.convertToFormat(QImage::Format_ARGB32_Premultiplied)));
            }
        }
        // The same transform/blur graph is not lowered again for every frame
        // of a time-invariant background.
        const auto &background = plan.scene.background;
        if (background.source.kind != BackgroundSource::Kind::dynamicFlow &&
            !background.source.isVideo()) {
            if (!prepared || !(prepared->scene == background)) {
                const auto lowered = renderer.backgroundImage(
                    background, SharedFrameRenderer::canvasPixels(plan.scene.canvasSize),
                    resources.wallpaper ? &*resources.wallpaper : nullptr, plan.scene.time);
                prepared = PreparedBackground{background, gpu.persistentCopy(lowered)};
            }
            resources.preparedBackground = prepared->image;
        }
        QImage composed;
        try {
            composed = gpu.readback(renderer.composite(plan, resources));
        } catch (const std::exception &error) {
            throw ExportError::failed(QString("无法合成输出帧：%1").arg(QString::fromUtf8(error.what())));
        }
        const qint64 start = hundredNanoseconds(outputTime);
        const qint64 end = hundredNanoseconds(double(timestamp.value + 90000 / job.frameRate) /
                                              timestamp.timescale);
        writer.appendVideo(composed, start, end - start);
        activity();
        if (audio)
            audio->advance(std::min(totalAudioFrames,
                                    std::llround(end / 1e7 * ExportAudioFormat::sampleRate) +
                                        ExportAudioFormat::sampleRate / 2),
                           activity);
        const qint64 done = index + 1;
        if (callbacks.progress && (done == totalFrames || done % progressInterval == 0))
            callbacks.progress(double(done) / double(totalFrames));
    }
    checkStop();
    if (audio)
        audio->advance(totalAudioFrames, activity);
    if (callbacks.stage)
        callbacks.stage(ExportStage::finishing);
    writer.finish();
    optimizeForNetworkUse(job.outputPath);
    watchdog.reset();
}
} // namespace DirectExportPipeline

namespace AudioOnlyExportPipeline {
void run(const DirectExportJob &job, const ExportCallbacks &callbacks) {
    if (!job.plan || !job.composition)
        throw ExportError::failed("缺少成片时间线");
    auto mixer = makeAudioMix(job);
    if (!mixer)
        throw ExportError(ExportError::Kind::noAudioToExport);
    if (callbacks.progress)
        callbacks.progress(0);
    ExportMediaWriter writer(job.outputPath, std::nullopt, ExportAudioFormat{});
    AudioCursor audio{*mixer, writer};
    const qint64 total = std::llround(renderDuration(job) * ExportAudioFormat::sampleRate);
    const qint64 step = ExportAudioFormat::sampleRate; // one second per report
    while (audio.written < total) {
        if (callbacks.cancelled && callbacks.cancelled())
            throw ExportError(ExportError::Kind::cancelled);
        audio.advance(std::min(total, audio.written + step), [] {});
        if (callbacks.progress)
            callbacks.progress(std::min(double(audio.written) / double(total), 0.99));
    }
    writer.finish();
    optimizeForNetworkUse(job.outputPath);
    if (callbacks.progress)
        callbacks.progress(1);
}
} // namespace AudioOnlyExportPipeline
} // namespace dogsc
