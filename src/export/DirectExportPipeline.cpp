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
#include "platform/windows/WindowsFaceRegionTracker.h"
#include "render/SharedFrameRenderer.h"
#include "storage/ProjectMediaExchange.h"
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPair>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>
#ifdef Q_OS_WIN
#include "platform/windows/MfByteStreamUtil.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <objbase.h>
#include <windows.h>
#include <winrt/base.h>
#endif
namespace dogsc {
namespace {
#ifdef Q_OS_WIN
QString formatWinrtError(const winrt::hresult_error &e) {
    const auto msg = QString::fromWCharArray(e.message().c_str()).trimmed();
    const auto code = QStringLiteral("0x%1").arg(static_cast<quint32>(e.code().value), 8, 16,
                                                 QLatin1Char('0'));
    return msg.isEmpty() ? QStringLiteral("Windows API error (%1)").arg(code)
                         : QStringLiteral("%1 (%2)").arg(msg, code);
}
#endif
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
        if (!QFileInfo::exists(resolved)) {
            throw ExportError(ExportError::Kind::missingAssetFile, ExportAssetRole::externalAudio,
                              ExportMediaKind::audio, resolved);
        }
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
        } catch (const ExportError &) {
            throw;
        } catch (const std::exception &err) {
            throw ExportError(ExportError::Kind::unreadableAsset, ExportAssetRole::externalAudio,
                              ExportMediaKind::audio, resolved, QString::fromUtf8(err.what()));
        }
    }
    QVector<InteractionSoundEvent> interactionEvents;
    if (job.project.audio.interactionSound.isActive()) {
        interactionEvents = collectInteractionSoundEvents(
            job.project, job.plan->pointer.mappedGroups(), job.plan->timeline.duration());
    }
    if (!system && !microphone && extraClips.empty() && interactionEvents.isEmpty())
        return nullptr;
    auto mixer = std::make_unique<TimelineAudioMixRenderer>(rate, channels);
    mixer->setTracks(std::move(system), std::move(microphone));
    mixer->setAudioClips(std::move(extraClips));
    for (const auto &cue : job.project.timeline.subtitleCues)
        if (cue.timing.duration > 0)
            speechRanges.push_back({cue.timing.startTime, cue.timing.endTime()});
    mixer->setSpeechRanges(std::move(speechRanges));
    mixer->setInteractionSound(job.project.audio.interactionSound, std::move(interactionEvents));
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

void ExportCompositionVideoReader::setInterruption(std::function<bool()> interrupted) {
    m_interrupted = std::move(interrupted);
    for (auto it = m_readers.begin(); it != m_readers.end(); ++it) {
        if (it.value() && it.value()->reader)
            it.value()->reader->setInterruption(m_interrupted);
    }
}

ExportCompositionVideoReader::ReaderEntry *
ExportCompositionVideoReader::readerForPath(const QString &path) {
    const QString key = path.isEmpty() ? m_defaultPath : path;
    if (const auto it = m_readers.constFind(key); it != m_readers.cend())
        return it.value().get();
    auto entry = std::make_shared<ReaderEntry>();
    entry->transform = preferredTransform(key);
    entry->reader = std::make_unique<VideoReader>(key);
    if (m_interrupted)
        entry->reader->setInterruption(m_interrupted);
    auto *raw = entry.get();
    m_readers.insert(key, std::move(entry));
    return raw;
}

int ExportCompositionVideoReader::segmentIndex(double outputTime) const {
    const auto &segments = m_track.segments();
    if (segments.isEmpty() || !std::isfinite(outputTime) || outputTime < -1e-6)
        return -1;
    for (int index = 0; index < segments.size(); ++index) {
        const double start = segments[index].outputStart;
        const double end = start + segments[index].outputDuration;
        if (outputTime >= start - 1e-6 && outputTime < end)
            return index;
    }
    // Floating-point gaps between adjacent cut segments or the final ceiling-rounded
    // schedule frame: snap cleanly to the adjacent/last segment within one frame step.
    for (int index = 0; index < segments.size(); ++index) {
        const double start = segments[index].outputStart;
        const double end = start + segments[index].outputDuration;
        if (outputTime >= start - 1e-4 && outputTime <= end + 1e-4)
            return index;
    }
    const auto &last = segments.back();
    const double lastEnd = last.outputStart + last.outputDuration;
    if (outputTime >= lastEnd && outputTime <= lastEnd + 0.05)
        return int(segments.size() - 1);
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
        const double clampedOut =
            std::clamp(outputTime, seg.outputStart,
                       seg.outputStart + std::max(seg.outputDuration - 1e-6, 0.0));
        const double targetFileTime =
            seg.sourceStart + std::max(clampedOut - seg.outputStart, 0.0) * seg.sourceTimeScale;
        const double end = std::max(m_reader->duration() - 1e-4, 0.0);
        if (const auto decoded = m_reader->frameAt(std::clamp(targetFileTime, 0.0, end))) {
            if (onRead)
                onRead();
            first = oriented(decoded->image);
            m_pending = next();
        }
        // Keep last valid picture across degenerate cut boundaries so cuts near EOF never fail.
        m_current = first ? first : (m_holds ? ExportCameraCutContinuity::frame(previous, first) : previous);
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
void ExportLoopingWallpaperVideoReader::setInterruption(std::function<bool()> interrupted) {
    m_reader.setInterruption(std::move(interrupted));
}
std::optional<QImage> ExportLoopingWallpaperVideoReader::frame(double outputTime) {
    const auto decoded = m_reader.loopingFrameAt(outputTime);
    if (!decoded)
        return std::nullopt;
    return orientedImage(decoded->image, m_transform);
}

// MARK: - Video pipeline

namespace DirectExportPipeline {
namespace {
#ifdef Q_OS_WIN
struct ThreadApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ThreadApartment() {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};
std::optional<ExportVideoCodec> probeSourceVideoCodec(const QString &path) {
    ThreadApartment apartment;
    const bool mfStarted = SUCCEEDED(MFStartup(MF_VERSION));
    if (!mfStarted)
        return std::nullopt;
    struct MfGuard {
        ~MfGuard() {
            MFShutdown();
        }
    } mfGuard;
    winrt::com_ptr<IMFSourceReader> reader;
    if (FAILED(openMfSourceReader(path, nullptr, reader.put())))
        return std::nullopt;
    winrt::com_ptr<IMFMediaType> type;
    if (FAILED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                                          0, type.put())))
        return std::nullopt;
    GUID subtype{};
    if (FAILED(type->GetGUID(MF_MT_SUBTYPE, &subtype)))
        return std::nullopt;
    if (subtype == MFVideoFormat_H264)
        return ExportVideoCodec::h264;
    if (subtype == MFVideoFormat_HEVC)
        return ExportVideoCodec::hevc;
    return std::nullopt;
}
#else
std::optional<ExportVideoCodec> probeSourceVideoCodec(const QString &) {
    return std::nullopt;
}
#endif
} // namespace

bool canFastCopy(const DirectExportJob &job) {
    if (!job.plan || !job.composition || job.sourcePath.isEmpty())
        return false;
    if (job.outputRange.has_value())
        return false;
    const auto &project = job.project;
    const auto &tl = project.timeline;
    if (tl.sourceSequence.segments.has_value())
        return false;
    const auto &primarySegs = job.composition->primaryVideo.segments();
    if (primarySegs.size() != 1)
        return false;
    const auto &seg = primarySegs.front();
    if (!seg.sourcePathOverride.isEmpty() || std::abs(seg.sourceTimeScale - 1.0) > 1e-6 ||
        seg.outputStart > 1e-6)
        return false;

    const QFileInfo info(job.sourcePath);
    if (!info.isFile() || info.suffix().compare(QStringLiteral("mp4"), Qt::CaseInsensitive) != 0)
        return false;
    if (!readIsoMovieTracks(job.sourcePath))
        return false;

    const auto &c = project.canvas;
    const auto crop = c.crop.clamped();
    if (std::abs(crop.x) > 1e-5 || std::abs(crop.y) > 1e-5 ||
        std::abs(crop.width - 1.0) > 1e-5 || std::abs(crop.height - 1.0) > 1e-5)
        return false;
    if (c.padding > 1e-5 || c.cornerRadius > 1e-5 || c.borderWidth > 1e-5 ||
        std::abs(c.contentScale - 1.0) > 1e-5 || std::abs(c.contentPosition.x - 0.5) > 1e-5 ||
        std::abs(c.contentPosition.y - 0.5) > 1e-5 || c.screenFrame != ScreenFrameStyle::none ||
        c.aspectRatio != CanvasAspectRatio::adaptive)
        return false;

    if (project.openingSequence.isEnabled || job.cameraPath.has_value() ||
        job.composition->camera.has_value() || job.microphonePath.has_value() ||
        job.composition->microphone.has_value() || project.camera.beauty.isEnabled())
        return false;
    if (!job.stickerImages.isEmpty())
        return false;
    for (const auto &ps : job.plan->pointer.segments())
        if (!ps.track.events().isEmpty())
            return false;
    if (!tl.zoomClips.isEmpty() || !tl.screenMotionClips.isEmpty() ||
        !tl.cameraMotionClips.isEmpty() || !tl.mosaicClips.isEmpty() ||
        !tl.stickerClips.isEmpty() || !tl.audioClips.isEmpty() || !tl.videoClips.isEmpty() ||
        !tl.subtitleCues.isEmpty() || !tl.animationClips.isEmpty() ||
        !tl.segmentSceneStyles.isEmpty() || !tl.segmentTransitions.isEmpty() ||
        !tl.primarySegmentAudioOverrides.isEmpty())
        return false;

    const auto probe = MediaAnalyzer::probe(job.sourcePath);
    if (!probe.video || !probe.video->displaySize || !probe.video->timeRange)
        return false;
    const auto &t = probe.video->transform;
    if (std::abs(t[0] - 1.0) > 1e-4 || std::abs(t[1]) > 1e-4 || std::abs(t[2]) > 1e-4 ||
        std::abs(t[3] - 1.0) > 1e-4)
        return false;

    const int srcW = std::max(int(std::lround(probe.video->displaySize->width())), 2);
    const int srcH = std::max(int(std::lround(probe.video->displaySize->height())), 2);
    const QSize sourceEncoded((srcW + 1) & ~1, (srcH + 1) & ~1);
    const QSize targetEncoded((job.canvasSize.width() + 1) & ~1,
                              (job.canvasSize.height() + 1) & ~1);
    if (sourceEncoded != targetEncoded)
        return false;
    if (probe.video->nominalFrameRate && job.frameRate > 0 &&
        std::abs(*probe.video->nominalFrameRate - double(job.frameRate)) > 5.0)
        return false;

    if (probe.audio) {
        if (project.audio.isSystemMuted || std::abs(project.audio.systemVolume - 1.0) > 1e-4)
            return false;
    }

    const auto sourceCodec = probeSourceVideoCodec(job.sourcePath);
    if (!sourceCodec || *sourceCodec != project.exportSettings.resolvedVideoCodec())
        return false;

    return true;
}

void copyRawSource(const QString &sourcePath, const QString &outputPath,
                   const ExportCallbacks &callbacks) {
    if (callbacks.cancelled && callbacks.cancelled())
        throw ExportError(ExportError::Kind::cancelled);
    QFile src(sourcePath);
    if (!src.open(QIODevice::ReadOnly))
        throw ExportError::failed(QString("无法读取原始视频文件：%1").arg(sourcePath));
    const qint64 totalBytes = src.size();
    if (totalBytes <= 0)
        throw ExportError::failed(QString("原始视频文件为空：%1").arg(sourcePath));
    QFile dst(outputPath);
    if (!dst.open(QIODevice::WriteOnly | QIODevice::Truncate))
        throw ExportError::failed(QString("无法创建输出文件：%1").arg(outputPath));

    constexpr qint64 chunkSize = 4 * 1024 * 1024;
    std::vector<char> buffer(size_t(std::min<qint64>(chunkSize, totalBytes)));
    qint64 copied = 0;
    if (callbacks.progress)
        callbacks.progress(0.0);
    while (copied < totalBytes) {
        if (callbacks.cancelled && callbacks.cancelled()) {
            dst.close();
            QFile::remove(outputPath);
            throw ExportError(ExportError::Kind::cancelled);
        }
        const qint64 n = src.read(buffer.data(), qint64(buffer.size()));
        if (n < 0) {
            dst.close();
            QFile::remove(outputPath);
            throw ExportError::failed("读取原始视频数据失败");
        }
        if (n == 0)
            break;
        qint64 written = 0;
        while (written < n) {
            const qint64 w = dst.write(buffer.data() + written, n - written);
            if (w <= 0) {
                dst.close();
                QFile::remove(outputPath);
                throw ExportError::failed("写入输出视频数据失败");
            }
            written += w;
        }
        copied += n;
        if (callbacks.progress)
            callbacks.progress(std::min(0.95, 0.95 * double(copied) / double(totalBytes)));
    }
    if (!dst.flush()) {
        dst.close();
        QFile::remove(outputPath);
        throw ExportError::failed("刷新输出视频缓冲失败");
    }
    dst.close();
    src.close();
    if (callbacks.cancelled && callbacks.cancelled()) {
        QFile::remove(outputPath);
        throw ExportError(ExportError::Kind::cancelled);
    }
    if (callbacks.stage)
        callbacks.stage(ExportStage::finishing);
    optimizeForNetworkUse(outputPath);
    if (callbacks.progress)
        callbacks.progress(1.0);
}

void run(const DirectExportJob &job, const ExportCallbacks &callbacks, double watchdogTimeout) {
    if (!job.plan || !job.composition)
        throw ExportError::failed("缺少成片时间线");
    if (canFastCopy(job)) {
        copyRawSource(job.sourcePath, job.outputPath, callbacks);
        return;
    }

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
    const int width = job.canvasSize.width(), height = job.canvasSize.height();
    const QSize encodedSize((width + 1) & ~1, (height + 1) & ~1);
    const size_t nv12Bytes = size_t(encodedSize.width()) * size_t(encodedSize.height()) * 3 / 2;
    const qint64 totalAudioFrames = std::llround(duration * ExportAudioFormat::sampleRate);
    const int progressInterval = std::max(job.frameRate / 10, 1);

    EditorCanvasPlaybackTrackCache trackCache(job.project);
    const auto tracks = trackCache.tracks(job.project, projectDuration);
    QHash<QString, CursorAssetMetrics> metricsByAssetId;
    for (auto it = job.cursorSources.cbegin(); it != job.cursorSources.cend(); ++it)
        metricsByAssetId.insert(it.key(), it->metrics);
    const auto styleCursor = job.cursorSources.constFind(job.project.cursorStyle.assetId);

    // Span-level export cache (10s GOP spans): unchanged spans bypass decode + GPU compositing.
    PreparedVideoCache spanCache(job.spanCacheDirectory);
    const QString projectTag = PreparedVideoCache::projectTagForPackage(job.packagePath);
    QVector<PreparedVideoSpan> spans;
    QVector<QString> spanFps;
    QVector<std::optional<QVector<QByteArray>>> cachedSpanFrames;
    QVector<int> frameSpanIndex;
    ExportSpanCacheStats spanStats;
    if (job.enableSpanCache) {
        spans = PreparedVideoSpan::split(duration, job.frameRate);
        const bool spansCoverTotal =
            !spans.isEmpty() && (spans.last().firstFrame + spans.last().frameCount) == totalFrames;
        if (spansCoverTotal) {
            spanStats.totalSpans = int(spans.size());
            spanFps.resize(spans.size());
            cachedSpanFrames.resize(spans.size());
            frameSpanIndex.fill(-1, int(totalFrames));
            const QFileInfo srcFi(job.sourcePath);
            const QFileInfo camFi(job.cameraPath ? *job.cameraPath : QString{});
            const QString codecStr =
                job.project.exportSettings.resolvedVideoCodec() == ExportVideoCodec::hevc
                    ? QStringLiteral("hevc")
                    : QStringLiteral("h264");
            const auto qual = job.project.exportSettings.resolvedQuality();
            const QString qualityStr = qual == ExportQuality::compact
                                           ? QStringLiteral("compact")
                                           : (qual == ExportQuality::maximum
                                                  ? QStringLiteral("maximum")
                                                  : QStringLiteral("high"));
            for (int s = 0; s < spans.size(); ++s) {
                PreparedVideoSpan shifted = spans[s];
                shifted.start += offset;
                SpanFingerprintInput fpIn;
                fpIn.sourcePath = job.sourcePath;
                fpIn.sourceSize = srcFi.size();
                fpIn.sourceMtimeMs = srcFi.lastModified().toMSecsSinceEpoch();
                if (job.cameraPath) {
                    fpIn.cameraPath = *job.cameraPath;
                    fpIn.cameraSize = camFi.size();
                    fpIn.cameraMtimeMs = camFi.lastModified().toMSecsSinceEpoch();
                }
                fpIn.span = shifted;
                fpIn.width = encodedSize.width();
                fpIn.height = encodedSize.height();
                fpIn.fps = job.frameRate;
                fpIn.codec = codecStr;
                fpIn.quality = qualityStr;
                fpIn.spanSceneDigest = PreparedVideoCache::computeProjectSpanDigest(job.project, shifted);
                spanFps[s] = PreparedVideoCache::computeSpanFingerprint(fpIn);
                cachedSpanFrames[s] = spanCache.loadSpanFrames(
                    spanFps[s], encodedSize.width(), encodedSize.height(), spans[s].frameCount);
                if (cachedSpanFrames[s].has_value())
                    ++spanStats.cachedSpanHits;
                else
                    ++spanStats.renderedSpanMisses;
                for (int f = spans[s].firstFrame; f < spans[s].firstFrame + spans[s].frameCount; ++f)
                    frameSpanIndex[f] = s;
            }
        } else {
            spans.clear();
        }
    }
    const bool spanCacheActive = !spans.isEmpty();
    if (callbacks.cacheReuse && spanStats.totalSpans > 0)
        callbacks.cacheReuse(spanStats.cachedSpanHits, spanStats.totalSpans);

    struct DecodedFramePacket {
        qint64 index = 0;
        qint64 start100ns = 0;
        qint64 duration100ns = 0;
        int cachedSpanIndex = -1;
        int cachedSpanLocalFrame = 0;
        QImage screenImage;
        std::optional<QImage> cameraImage;
        std::optional<QImage> wallpaperFrame;
        QHash<QString, QImage> videoOverlays;
        QVector<CameraBeautyFaceRegion> cameraFaceRegions;
        FrameRenderPlan plan;
    };
    struct EncodedFramePacket {
        qint64 index = 0;
        qint64 start100ns = 0;
        qint64 duration100ns = 0;
        std::vector<uchar> nv12;
    };
    struct PipelineState {
        std::mutex mutex;
        std::condition_variable decodeCv;
        std::condition_variable gpuCv;
        std::condition_variable encodeCv;
        std::deque<DecodedFramePacket> decodedQueue;
        std::deque<EncodedFramePacket> encodedQueue;
        std::vector<std::vector<uchar>> nv12Pool;
        bool decodeDone = false;
        bool gpuDone = false;
        std::atomic_bool abortFlag{false};
        std::exception_ptr firstError;
    } state;

    constexpr size_t maxDecodedQueue = 4;
    constexpr size_t maxEncodedQueue = 6;

    std::atomic_bool stalled = false;
    std::optional<ExportActivityWatchdog> watchdog;
    watchdog.emplace(
        [&] {
            stalled = true;
            state.abortFlag.store(true);
            state.decodeCv.notify_all();
            state.gpuCv.notify_all();
            state.encodeCv.notify_all();
        },
        watchdogTimeout);
    const auto activity = [&] { watchdog->recordProgress(); };
    const auto checkStop = [&] {
        if (stalled.load())
            throw ExportError::failed("媒体处理已超过 120 秒没有进展，导出已停止。请重试导出。");
        if (callbacks.cancelled && callbacks.cancelled())
            throw ExportError(ExportError::Kind::cancelled);
    };
    const auto failWith = [&](std::exception_ptr ep) {
        {
            std::lock_guard lock(state.mutex);
            if (!state.firstError)
                state.firstError = ep;
            state.abortFlag.store(true);
        }
        state.decodeCv.notify_all();
        state.gpuCv.notify_all();
        state.encodeCv.notify_all();
    };

    // Stage 1: Dedicated decode & frame-plan producer thread.
    std::thread decodeThread([&] {
#ifdef Q_OS_WIN
        ThreadApartment apartment;
#endif
        try {
            auto decodeInterrupted = [&]() -> bool {
                return state.abortFlag.load() || stalled.load() ||
                       (callbacks.cancelled && callbacks.cancelled());
            };
            std::unique_ptr<ExportCompositionVideoReader> screen, camera;
            try {
                screen = std::make_unique<ExportCompositionVideoReader>(
                    job.sourcePath, job.composition->primaryVideo);
#ifdef Q_OS_WIN
            } catch (const winrt::hresult_error &err) {
                throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                  ExportAssetRole::screenRecording, ExportMediaKind::video, {},
                                  formatWinrtError(err));
#endif
            } catch (const std::exception &) {
                throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                  ExportAssetRole::screenRecording, ExportMediaKind::video);
            } catch (...) {
                throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                  ExportAssetRole::screenRecording, ExportMediaKind::video);
            }
            screen->onRead = activity;
            screen->setInterruption(decodeInterrupted);
            if (job.composition->camera && job.cameraPath) {
                try {
                    camera = std::make_unique<ExportCompositionVideoReader>(
                        *job.cameraPath, *job.composition->camera, true);
#ifdef Q_OS_WIN
                } catch (const winrt::hresult_error &err) {
                    throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                      ExportAssetRole::cameraRecording, ExportMediaKind::video, {},
                                      formatWinrtError(err));
#endif
                } catch (const std::exception &) {
                    throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                      ExportAssetRole::cameraRecording, ExportMediaKind::video);
                } catch (...) {
                    throw ExportError(ExportError::Kind::cannotReadMediaTrack,
                                      ExportAssetRole::cameraRecording, ExportMediaKind::video);
                }
                camera->onRead = activity;
                camera->setInterruption(decodeInterrupted);
            }
            std::optional<ExportLoopingWallpaperVideoReader> wallpaperVideo;
            if (job.wallpaperVideoPath) {
                if (!QFileInfo::exists(*job.wallpaperVideoPath)) {
                    throw ExportError(ExportError::Kind::missingAssetFile,
                                      ExportAssetRole::wallpaper, ExportMediaKind::video,
                                      *job.wallpaperVideoPath);
                }
                try {
                    wallpaperVideo.emplace(*job.wallpaperVideoPath);
                    wallpaperVideo->setInterruption(decodeInterrupted);
                } catch (const ExportError &) {
                    throw;
                } catch (const VideoReaderInterrupted &) {
                    throw;
#ifdef Q_OS_WIN
                } catch (const winrt::hresult_error &err) {
                    throw ExportError(ExportError::Kind::unreadableAsset,
                                      ExportAssetRole::wallpaper, ExportMediaKind::video,
                                      *job.wallpaperVideoPath, formatWinrtError(err));
#endif
                } catch (const std::exception &err) {
                    throw ExportError(ExportError::Kind::unreadableAsset,
                                      ExportAssetRole::wallpaper, ExportMediaKind::video,
                                      *job.wallpaperVideoPath, QString::fromUtf8(err.what()));
                } catch (...) {
                    throw ExportError(ExportError::Kind::unreadableAsset,
                                      ExportAssetRole::wallpaper, ExportMediaKind::video,
                                      *job.wallpaperVideoPath,
                                      QStringLiteral("读取壁纸视频时发生未知错误。"));
                }
            }
            QHash<QString, std::shared_ptr<VideoReader>> overlayVideoReaders;
            QHash<QString, QTransform> overlayVideoTransforms;
            std::unique_ptr<WindowsFaceRegionTracker> faceTracker;

            for (qint64 index = 0; index < totalFrames; ++index) {
                if (state.abortFlag.load())
                    return;
                checkStop();
                const auto timestamp = *schedule->frame(index);
                const double outputTime = double(timestamp.value) / timestamp.timescale;
                const double target = offset + outputTime;
                if (spanCacheActive && index < frameSpanIndex.size()) {
                    const int s = frameSpanIndex[int(index)];
                    if (s >= 0 && cachedSpanFrames[s].has_value()) {
                        DecodedFramePacket pkt;
                        pkt.index = index;
                        pkt.start100ns = hundredNanoseconds(outputTime);
                        const qint64 end100ns = hundredNanoseconds(
                            double(timestamp.value + schedule->frameTicks()) / timestamp.timescale);
                        pkt.duration100ns = std::max<qint64>(end100ns - pkt.start100ns, 1);
                        pkt.cachedSpanIndex = s;
                        pkt.cachedSpanLocalFrame = int(index - spans[s].firstFrame);
                        std::unique_lock lock(state.mutex);
                        while (state.decodedQueue.size() >= maxDecodedQueue && !state.abortFlag.load()) {
                            state.decodeCv.wait_for(lock, std::chrono::milliseconds(50));
                            if (!state.abortFlag.load() &&
                                (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                                lock.unlock();
                                checkStop();
                            }
                        }
                        if (state.abortFlag.load())
                            return;
                        state.decodedQueue.push_back(std::move(pkt));
                        lock.unlock();
                        state.gpuCv.notify_one();
                        continue;
                    }
                }
                if (!screen->covers(target))
                    throw ExportError::failed("成片时间没有对应的主录屏片段");
                auto screenImage = screen->frame(target);
                if (!screenImage)
                    throw ExportError::failed("没有读到可渲染的视频帧");
                std::optional<QImage> cameraImage = camera ? camera->frame(target) : std::nullopt;
                if (cameraImage && job.cameraContentCrop)
                    // 与编辑预览一致：带黑边的摄像头素材按内容区裁剪。
                    cameraImage = cameraImage->copy(
                        CameraLetterboxAnalysis::pixelCropRect(cameraImage->size(),
                                                               *job.cameraContentCrop)
                            .toAlignedRect());
                QVector<CameraBeautyFaceRegion> cameraFaceRegions;
                if (job.project.camera.beauty.isEnabled()) {
                    if (!faceTracker)
                        faceTracker = std::make_unique<WindowsFaceRegionTracker>();
                    if (cameraImage)
                        faceTracker->submitFrame(*cameraImage, target);
                    else if (job.project.capture.source == CaptureSource::cameraOnly)
                        faceTracker->submitFrame(*screenImage, target);
                    cameraFaceRegions = faceTracker->regionsAt(target);
                }

                FrameSceneRequest request;
                request.time = target;
                request.canvasSize = QSizeF(job.canvasSize);
                request.sourceAspectRatio =
                    double(screenImage->width()) / std::max(screenImage->height(), 1);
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

                DecodedFramePacket pkt;
                pkt.index = index;
                pkt.start100ns = hundredNanoseconds(outputTime);
                const qint64 end100ns = hundredNanoseconds(
                    double(timestamp.value + schedule->frameTicks()) / timestamp.timescale);
                pkt.duration100ns = std::max<qint64>(end100ns - pkt.start100ns, 1);
                pkt.plan = evaluateFrameRenderPlan(
                    job.project, request, projectDuration, job.frameRate,
                    job.plan->camera ? &*job.plan->camera : nullptr);
                pkt.screenImage = std::move(*screenImage);
                pkt.cameraImage = std::move(cameraImage);
                pkt.cameraFaceRegions = std::move(cameraFaceRegions);

                if (wallpaperVideo) {
                    pkt.wallpaperFrame = wallpaperVideo->frame(target);
                    activity();
                }
                for (const auto &vo : pkt.plan.scene.videoOverlays) {
                    const QString resolved = ProjectMediaExchange::resolvePackageMediaPath(
                        job.packagePath, vo.sourcePath);
                    auto reader = overlayVideoReaders.value(resolved);
                    if (!reader) {
                        if (!QFileInfo::exists(resolved)) {
                            throw ExportError(ExportError::Kind::missingAssetFile,
                                              ExportAssetRole::videoOverlay,
                                              ExportMediaKind::video, resolved);
                        }
                        try {
                            reader = std::make_shared<VideoReader>(resolved);
                            reader->setInterruption(decodeInterrupted);
                            overlayVideoReaders.insert(resolved, reader);
                            overlayVideoTransforms.insert(resolved, preferredTransform(resolved));
                        } catch (const ExportError &) {
                            throw;
                        } catch (const VideoReaderInterrupted &) {
                            throw;
#ifdef Q_OS_WIN
                        } catch (const winrt::hresult_error &err) {
                            throw ExportError(ExportError::Kind::unreadableAsset,
                                              ExportAssetRole::videoOverlay,
                                              ExportMediaKind::video, resolved,
                                              formatWinrtError(err));
#endif
                        } catch (const std::exception &err) {
                            throw ExportError(ExportError::Kind::unreadableAsset,
                                              ExportAssetRole::videoOverlay,
                                              ExportMediaKind::video, resolved,
                                              QString::fromUtf8(err.what()));
                        } catch (...) {
                            throw ExportError(ExportError::Kind::unreadableAsset,
                                              ExportAssetRole::videoOverlay,
                                              ExportMediaKind::video, resolved,
                                              QStringLiteral("读取叠加视频时发生未知错误。"));
                        }
                    }
                    const double end = std::max(reader->duration() - 1e-4, 0.0);
                    if (const auto decoded =
                            reader->frameAt(std::clamp(vo.sourceTime, 0.0, end))) {
                        pkt.videoOverlays.insert(
                            vo.id,
                            orientedImage(decoded->image, overlayVideoTransforms.value(resolved)));
                    }
                }

                std::unique_lock lock(state.mutex);
                while (state.decodedQueue.size() >= maxDecodedQueue && !state.abortFlag.load()) {
                    state.decodeCv.wait_for(lock, std::chrono::milliseconds(50));
                    if (!state.abortFlag.load() &&
                        (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                        lock.unlock();
                        checkStop();
                    }
                }
                if (state.abortFlag.load())
                    return;
                state.decodedQueue.push_back(std::move(pkt));
                lock.unlock();
                state.gpuCv.notify_one();
            }
            {
                std::lock_guard lock(state.mutex);
                state.decodeDone = true;
            }
            state.gpuCv.notify_all();
        } catch (const VideoReaderInterrupted &) {
            if (state.abortFlag.load())
                return;
            try {
                checkStop();
                failWith(std::make_exception_ptr(ExportError(ExportError::Kind::cancelled)));
            } catch (...) {
                failWith(std::current_exception());
            }
        } catch (...) {
            failWith(std::current_exception());
        }
    });

    // Stage 3: Dedicated MF H.264/HEVC encoder & audio mix consumer thread.
    std::thread encodeThread([&] {
#ifdef Q_OS_WIN
        ThreadApartment apartment;
#endif
        try {
            auto mixer = makeAudioMix(job);
            const auto codec = job.project.exportSettings.resolvedVideoCodec();
            const auto quality = job.project.exportSettings.resolvedQuality();
            ExportMediaWriter writer(
                job.outputPath,
                ExportVideoFormat{job.canvasSize, job.frameRate,
                                  exportDeliveryVideoBitrate(width, height, job.frameRate, codec,
                                                             quality),
                                  codec},
                mixer ? std::optional(ExportAudioFormat{}) : std::nullopt);
            std::optional<AudioCursor> audio;
            if (mixer)
                audio.emplace(AudioCursor{*mixer, writer});

            for (;;) {
                EncodedFramePacket pkt;
                {
                    std::unique_lock lock(state.mutex);
                    while (state.encodedQueue.empty() && !state.gpuDone &&
                           !state.abortFlag.load()) {
                        state.encodeCv.wait_for(lock, std::chrono::milliseconds(50));
                        if (!state.abortFlag.load() &&
                            (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                            lock.unlock();
                            checkStop();
                        }
                    }
                    if (state.abortFlag.load())
                        return;
                    if (state.encodedQueue.empty() && state.gpuDone)
                        break;
                    pkt = std::move(state.encodedQueue.front());
                    state.encodedQueue.pop_front();
                }
                state.gpuCv.notify_one();

                checkStop();
                writer.appendNv12(pkt.nv12.data(), pkt.start100ns, pkt.duration100ns);
                {
                    std::lock_guard lock(state.mutex);
                    state.nv12Pool.push_back(std::move(pkt.nv12));
                }
                activity();
                const qint64 end100ns = pkt.start100ns + pkt.duration100ns;
                if (audio)
                    audio->advance(std::min(totalAudioFrames,
                                            std::llround(end100ns / 1e7 *
                                                         ExportAudioFormat::sampleRate) +
                                                ExportAudioFormat::sampleRate / 2),
                                   activity);
                const qint64 done = pkt.index + 1;
                if (callbacks.progress && (done == totalFrames || done % progressInterval == 0))
                    callbacks.progress(double(done) / double(totalFrames));
            }
            checkStop();
            if (audio)
                audio->advance(totalAudioFrames, activity);
            if (callbacks.stage)
                callbacks.stage(ExportStage::finishing);
            writer.finish();
        } catch (...) {
            failWith(std::current_exception());
        }
    });

    // Always abort & join worker threads on any early exit or exception.
    struct ScopeCleanup {
        PipelineState &state;
        std::thread &decodeThread;
        std::thread &encodeThread;
        ~ScopeCleanup() {
            state.abortFlag.store(true);
            state.decodeCv.notify_all();
            state.gpuCv.notify_all();
            state.encodeCv.notify_all();
            if (decodeThread.joinable())
                decodeThread.join();
            if (encodeThread.joinable())
                encodeThread.join();
        }
    } cleanup{state, decodeThread, encodeThread};

    // Stage 2: GPU composite + HLSL NV12 conversion & readback on this worker thread.
    try {
        D3D11ImagePipeline gpu;
        SharedFrameRenderer renderer(gpu);

        std::optional<GpuImage> wallpaperImage;
        if (job.wallpaperImage)
            wallpaperImage = gpu.upload(*job.wallpaperImage);
        QHash<QString, GpuImage> stickers;
        for (auto it = job.stickerImages.cbegin(); it != job.stickerImages.cend(); ++it)
            stickers.insert(it.key(), gpu.upload(*it));

        struct AnimatedStickerSequence {
            struct Frame {
                GpuImage image;
                int cumulativeEndMs = 0;
            };
            QVector<Frame> frames;
            int totalDurationMs = 0;
        };
        QHash<QString, AnimatedStickerSequence> animatedStickers;
        QHash<QString, QString> stickerLoadErrors;
        for (auto it = job.stickerPaths.cbegin(); it != job.stickerPaths.cend(); ++it) {
            const QString &path = it.value();
            QImageReader reader(path);
            if (!reader.canRead()) {
                if (!job.stickerImages.contains(it.key())) {
                    const QString reason = reader.errorString().isEmpty()
                                               ? QStringLiteral("贴纸文件缺失或无法读取")
                                               : reader.errorString();
                    stickerLoadErrors.insert(it.key(), reason);
                }
                continue;
            }
            if (reader.supportsAnimation() && reader.imageCount() > 1) {
                AnimatedStickerSequence seq;
                int cumulativeMs = 0;
                QImage frameImg;
                while (reader.read(&frameImg)) {
                    if (frameImg.isNull())
                        continue;
                    const int delayMs = std::max(reader.nextImageDelay(), 20);
                    cumulativeMs += delayMs;
                    seq.frames.push_back({gpu.upload(frameImg), cumulativeMs});
                }
                seq.totalDurationMs = cumulativeMs;
                if (!seq.frames.isEmpty())
                    animatedStickers.insert(it.key(), std::move(seq));
            }
        }

        QString cursorAssetId;
        std::optional<GpuImage> cursorImage;
        struct PreparedBackground {
            FrameBackgroundScene scene;
            GpuImage image;
        };
        std::optional<PreparedBackground> prepared;
        struct StaticFrameKey {
            qint64 screenKey = 0;
            qint64 cameraKey = 0;
            bool hasCamera = false;
            qint64 wallpaperKey = 0;
            bool hasWallpaper = false;
            QVector<QPair<QString, int>> animatedStickerFrames;
            QVector<CameraBeautyFaceRegion> cameraFaceRegions;
            FrameScene normalizedScene;
            bool operator==(const StaticFrameKey &) const = default;
        };
        std::optional<StaticFrameKey> lastStaticKey;
        std::vector<uchar> lastStaticNv12;
        QVector<QVector<QByteArray>> missSpanAccum;
        if (spanCacheActive)
            missSpanAccum.resize(spans.size());

        for (;;) {
            DecodedFramePacket pkt;
            {
                std::unique_lock lock(state.mutex);
                while (state.decodedQueue.empty() && !state.decodeDone &&
                       !state.abortFlag.load()) {
                    state.gpuCv.wait_for(lock, std::chrono::milliseconds(50));
                    if (!state.abortFlag.load() &&
                        (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                        lock.unlock();
                        checkStop();
                    }
                }
                if (state.abortFlag.load())
                    break;
                if (state.decodedQueue.empty() && state.decodeDone)
                    break;
                pkt = std::move(state.decodedQueue.front());
                state.decodedQueue.pop_front();
            }
            state.decodeCv.notify_one();

            checkStop();

            if (pkt.cachedSpanIndex >= 0 && pkt.cachedSpanIndex < cachedSpanFrames.size() &&
                cachedSpanFrames[pkt.cachedSpanIndex].has_value()) {
                std::vector<uchar> nv12Buf;
                {
                    std::lock_guard lock(state.mutex);
                    if (!state.nv12Pool.empty()) {
                        nv12Buf = std::move(state.nv12Pool.back());
                        state.nv12Pool.pop_back();
                    }
                }
                if (nv12Buf.size() != nv12Bytes)
                    nv12Buf.resize(nv12Bytes);
                const QByteArray &cached = (*cachedSpanFrames[pkt.cachedSpanIndex])[pkt.cachedSpanLocalFrame];
                if (size_t(cached.size()) == nv12Bytes)
                    std::memcpy(nv12Buf.data(), cached.constData(), nv12Bytes);
                activity();
                {
                    std::unique_lock lock(state.mutex);
                    while (state.encodedQueue.size() >= maxEncodedQueue && !state.abortFlag.load()) {
                        state.gpuCv.wait_for(lock, std::chrono::milliseconds(50));
                        if (!state.abortFlag.load() &&
                            (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                            lock.unlock();
                            checkStop();
                        }
                    }
                    if (state.abortFlag.load())
                        break;
                    state.encodedQueue.push_back(
                        {pkt.index, pkt.start100ns, pkt.duration100ns, std::move(nv12Buf)});
                }
                state.encodeCv.notify_one();
                continue;
            }

            // Validate active stickers and resolve animated GIF frames before static reuse check.
            QVector<QPair<QString, int>> activeAnimatedFrames;
            for (const auto &st : pkt.plan.scene.stickers) {
                const auto animIt = animatedStickers.constFind(st.relativePath);
                if (animIt != animatedStickers.cend() && animIt->totalDurationMs > 0) {
                    const int timeMs =
                        int(std::llround(std::max(pkt.plan.scene.time, 0.0) * 1000.0)) %
                        animIt->totalDurationMs;
                    int frameIdx = int(animIt->frames.size()) - 1;
                    for (int fi = 0; fi < animIt->frames.size(); ++fi) {
                        if (timeMs < animIt->frames[fi].cumulativeEndMs) {
                            frameIdx = fi;
                            break;
                        }
                    }
                    activeAnimatedFrames.push_back({st.relativePath, frameIdx});
                } else if (!stickers.contains(st.relativePath)) {
                    const QString path = job.stickerPaths.value(st.relativePath, st.relativePath);
                    const QString reason = stickerLoadErrors.value(
                        st.relativePath, QStringLiteral("贴纸文件缺失或无法读取"));
                    throw ExportError(ExportError::Kind::unreadableAsset,
                                      ExportAssetRole::sticker, ExportMediaKind::video,
                                      path, reason);
                }
            }

            std::vector<uchar> nv12Buf;
            {
                std::lock_guard lock(state.mutex);
                if (!state.nv12Pool.empty()) {
                    nv12Buf = std::move(state.nv12Pool.back());
                    state.nv12Pool.pop_back();
                }
            }
            if (nv12Buf.size() != nv12Bytes)
                nv12Buf.resize(nv12Bytes);

            const auto &background = pkt.plan.scene.background;
            const auto &screenLook = pkt.plan.scene.screen.screenLook;
            const bool hasAnimatedLensTexture =
                screenLook.hasTexture() &&
                (*screenLook.texture == LensTexture::crt || *screenLook.texture == LensTexture::vhs ||
                 *screenLook.texture == LensTexture::film);
            const bool isStaticReusable =
                background.source.kind != BackgroundSource::Kind::dynamicFlow &&
                !background.source.isVideo() && pkt.plan.scene.videoOverlays.isEmpty() &&
                pkt.plan.scene.animations.isEmpty() && !hasAnimatedLensTexture &&
                !pkt.plan.scene.screen.screenExposure.isActive();
            std::optional<StaticFrameKey> currentStaticKey;
            if (isStaticReusable) {
                StaticFrameKey key;
                key.screenKey = pkt.screenImage.cacheKey();
                key.hasCamera = pkt.cameraImage.has_value();
                key.cameraKey = pkt.cameraImage ? pkt.cameraImage->cacheKey() : 0;
                key.hasWallpaper = pkt.wallpaperFrame.has_value();
                key.wallpaperKey = pkt.wallpaperFrame ? pkt.wallpaperFrame->cacheKey() : 0;
                key.animatedStickerFrames = activeAnimatedFrames;
                key.cameraFaceRegions = pkt.cameraFaceRegions;
                key.normalizedScene = pkt.plan.scene;
                key.normalizedScene.time = 0.0;
                currentStaticKey = std::move(key);
            }

            if (currentStaticKey && lastStaticKey && *currentStaticKey == *lastStaticKey &&
                lastStaticNv12.size() == nv12Bytes) {
                std::memcpy(nv12Buf.data(), lastStaticNv12.data(), nv12Bytes);
            } else {
                gpu.beginFrame();
                SharedFrameRenderResources resources;
                // Zero-copy direct BGRA/RGBA upload (no CPU convertToFormat).
                resources.screen = gpu.uploadFrame(pkt.screenImage);
                if (pkt.cameraImage)
                    resources.camera = gpu.uploadFrame(*pkt.cameraImage);
                resources.cameraFaceRegions = pkt.cameraFaceRegions;
                if (job.wallpaperVideoPath) {
                    if (pkt.wallpaperFrame)
                        resources.wallpaper = gpu.uploadFrame(*pkt.wallpaperFrame);
                } else {
                    resources.wallpaper = wallpaperImage;
                }
                if (pkt.plan.scene.cursor) {
                    if (pkt.plan.scene.cursor->assetId != cursorAssetId) {
                        cursorAssetId = pkt.plan.scene.cursor->assetId;
                        const auto source = job.cursorSources.constFind(cursorAssetId);
                        cursorImage = source != job.cursorSources.cend()
                                          ? std::optional(gpu.upload(source->image))
                                          : std::nullopt;
                    }
                    resources.cursor = cursorImage;
                }
                resources.stickers = stickers;
                for (const auto &af : activeAnimatedFrames) {
                    const auto animIt = animatedStickers.constFind(af.first);
                    if (animIt != animatedStickers.cend() && af.second >= 0 &&
                        af.second < animIt->frames.size()) {
                        resources.stickers.insert(af.first, animIt->frames[af.second].image);
                    }
                }
                for (auto it = pkt.videoOverlays.cbegin(); it != pkt.videoOverlays.cend(); ++it)
                    resources.videoOverlays.insert(it.key(), gpu.uploadFrame(it.value()));

                if (background.source.kind != BackgroundSource::Kind::dynamicFlow &&
                    !background.source.isVideo()) {
                    if (!prepared || !(prepared->scene == background)) {
                        const auto lowered = renderer.backgroundImage(
                            background,
                            SharedFrameRenderer::canvasPixels(pkt.plan.scene.canvasSize),
                            resources.wallpaper ? &*resources.wallpaper : nullptr,
                            pkt.plan.scene.time);
                        prepared = PreparedBackground{background, gpu.persistentCopy(lowered)};
                    }
                    resources.preparedBackground = prepared->image;
                }

                try {
                    const auto composed = renderer.composite(pkt.plan, resources);
                    gpu.readbackNv12(composed, encodedSize, nv12Buf.data());
                } catch (const std::exception &error) {
                    throw ExportError::failed(
                        QString("无法合成输出帧：%1").arg(QString::fromUtf8(error.what())));
                }
                if (currentStaticKey) {
                    lastStaticKey = std::move(currentStaticKey);
                    lastStaticNv12 = nv12Buf;
                } else {
                    lastStaticKey.reset();
                    lastStaticNv12.clear();
                }
            }
            if (spanCacheActive && pkt.index < frameSpanIndex.size()) {
                const int s = frameSpanIndex[int(pkt.index)];
                if (s >= 0 && !cachedSpanFrames[s].has_value()) {
                    auto &acc = missSpanAccum[s];
                    if (acc.isEmpty())
                        acc.reserve(spans[s].frameCount);
                    acc.push_back(QByteArray(reinterpret_cast<const char *>(nv12Buf.data()),
                                             qsizetype(nv12Buf.size())));
                    if (acc.size() == spans[s].frameCount) {
                        // Commit completed spans immediately (when disk has >= 1 GB free)
                        // so cancelling mid-export retains finished spans for the next export.
                        if (spanCache.hasEnoughDiskSpace()) {
                            spanCache.storeSpanFrames(spanFps[s], encodedSize.width(),
                                                      encodedSize.height(), job.frameRate, acc,
                                                      job.spanCacheMaxBytes, projectTag);
                        }
                        acc.clear();
                        acc.squeeze();
                    }
                }
            }
            activity();

            {
                std::unique_lock lock(state.mutex);
                while (state.encodedQueue.size() >= maxEncodedQueue && !state.abortFlag.load()) {
                    state.gpuCv.wait_for(lock, std::chrono::milliseconds(50));
                    if (!state.abortFlag.load() &&
                        (stalled.load() || (callbacks.cancelled && callbacks.cancelled()))) {
                        lock.unlock();
                        checkStop();
                    }
                }
                if (state.abortFlag.load())
                    break;
                state.encodedQueue.push_back(
                    {pkt.index, pkt.start100ns, pkt.duration100ns, std::move(nv12Buf)});
            }
            state.encodeCv.notify_one();
        }
        {
            std::lock_guard lock(state.mutex);
            state.gpuDone = true;
        }
        state.encodeCv.notify_all();
    } catch (...) {
        failWith(std::current_exception());
    }

    // Join both threads cleanly before finalizing or rethrowing.
    if (decodeThread.joinable())
        decodeThread.join();
    if (encodeThread.joinable())
        encodeThread.join();
    if (job.spanCacheStats)
        *job.spanCacheStats = spanStats;
    if (state.firstError)
        std::rethrow_exception(state.firstError);
    checkStop();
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
