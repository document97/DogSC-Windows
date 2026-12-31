#include "TimelinePreviewMedia.h"
#include "MediaAnalyzer.h"
#include "PlaybackEngine.h"
#include "VideoReader.h"
#include "core/CameraLetterbox.h"
#include "editor/AudioLoudness.h"
#include "storage/ProjectMediaExchange.h"
#include <QFileInfo>
#include <QTransform>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <winrt/base.h>
namespace dogsc {
namespace {
// The analysis runs on its own worker; balance only an apartment we created.
struct ComApartment {
    bool owned = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ~ComApartment() {
        if (owned)
            CoUninitialize();
    }
};
QString errorMessage(TimelinePreviewMediaError::Kind kind, const QString &role) {
    using K = TimelinePreviewMediaError::Kind;
    switch (kind) {
    case K::missingPrimaryRecording: return "找不到主录屏素材，无法构建剪辑预览。";
    case K::missingDeclaredMedia: return "项目声明包含" + role + "，但素材文件不可用。";
    case K::missingTrack: return role + "素材中没有可用轨道。";
    case K::invalidTrackRange: return role + "素材的时间范围无效。";
    }
    return {};
}
// Hashable media version: same fields as CameraLetterboxMediaVersion.
QString versionKey(const QString &path) {
    const auto version = EditorMediaFileVersion::read(path);
    const auto number = [](const auto &value) {
        return value ? QString::number(*value) : QStringLiteral("-");
    };
    return QStringList{version.standardizedPath, number(version.fileSystemNumber),
                       number(version.fileNumber), number(version.fileSize),
                       version.modificationDate
                           ? QString::number(version.modificationDate->toMSecsSinceEpoch())
                           : QStringLiteral("-")}
        .join(QChar(0));
}
struct LoadedTrack {
    MediaTimeRange timeRange;
    std::optional<QSizeF> displaySize;
};
const std::optional<MediaTrackProbe> &trackOf(const MediaFileProbe &probe, bool video) {
    return video ? probe.video : probe.audio;
}
// loadTrack(at:mediaType:role:) — a missing track or a non-numeric range throws.
LoadedTrack requiredTrack(const MediaFileProbe &probe, bool video, const QString &role) {
    const auto &track = trackOf(probe, video);
    if (!track)
        throw TimelinePreviewMediaError(TimelinePreviewMediaError::Kind::missingTrack, role);
    if (!track->timeRange)
        throw TimelinePreviewMediaError(TimelinePreviewMediaError::Kind::invalidTrackRange, role);
    return {*track->timeRange, video ? track->displaySize : std::nullopt};
}
// loadOptionalTrack: absence is fine, an invalid present track is not.
std::optional<LoadedTrack> optionalTrack(const MediaFileProbe &probe, bool video,
                                         const QString &role) {
    if (!trackOf(probe, video))
        return std::nullopt;
    return requiredTrack(probe, video, role);
}
MediaAssetInventory inventory(double assetDuration, const std::optional<LoadedTrack> &video,
                              const std::optional<LoadedTrack> &audio) {
    MediaAssetInventory result;
    result.duration = std::max(assetDuration, 0.0);
    if (video) {
        result.videoTimeRange = video->timeRange;
        result.duration = std::max(result.duration, std::max(video->timeRange.end(), 0.0));
        if (video->displaySize) {
            result.videoWidth = std::round(video->displaySize->width());
            result.videoHeight = std::round(video->displaySize->height());
        }
    }
    if (audio) {
        result.audioTimeRange = audio->timeRange;
        result.duration = std::max(result.duration, std::max(audio->timeRange.end(), 0.0));
    }
    // The preview loader's inventory carries no nominal frame rate.
    return result;
}
bool exists(const std::optional<EditorMediaInput> &input) {
    return input && QFileInfo(input->path).isFile();
}
void checkCancellation(const std::function<bool()> &cancelled) {
    if (cancelled())
        throw EditorMediaPreparationCancelled{};
}
} // namespace

TimelinePreviewMediaError::TimelinePreviewMediaError(Kind kind, const QString &role)
    : std::runtime_error(errorMessage(kind, role).toStdString()), m_kind(kind), m_role(role) {}

CameraLetterboxAnalysisCache::CameraLetterboxAnalysisCache(Analyzer analyzer, int limit)
    : m_analyzer([fn = std::move(analyzer)](const QString &path, const std::function<bool()> &) {
          return fn ? fn(path) : std::nullopt;
      }),
      m_limit(std::max(limit, 1)) {}

CameraLetterboxAnalysisCache::CameraLetterboxAnalysisCache(CancellableAnalyzer analyzer, int limit)
    : m_analyzer(std::move(analyzer)), m_limit(std::max(limit, 1)) {}

CameraLetterboxAnalysisCache &CameraLetterboxAnalysisCache::shared() {
    static CameraLetterboxAnalysisCache cache(
        CancellableAnalyzer{[](const QString &path, const std::function<bool()> &cancelled) {
            return analyzeCameraLetterbox(path, cancelled);
        }});
    return cache;
}

std::optional<NormalizedCrop>
CameraLetterboxAnalysisCache::value(const QString &path, const std::function<bool()> &cancelled) {
    if (cancelled && cancelled())
        return std::nullopt;
    const QString key = versionKey(path);
    std::shared_future<std::optional<NormalizedCrop>> task;
    std::promise<std::optional<NormalizedCrop>> promise;
    bool owner = false;
    {
        std::lock_guard lock(m_mutex);
        if (const auto found = m_tasks.find(key); found != m_tasks.end()) {
            task = found->second;
        } else {
            task = promise.get_future().share();
            m_tasks.emplace(key, task);
            m_order.push_back(key);
            if (m_order.size() > m_limit)
                m_tasks.erase(m_order.takeFirst());
            owner = true;
        }
    }
    if (owner) {
        std::optional<NormalizedCrop> result;
        bool wasCancelled = false;
        try {
            result = m_analyzer ? m_analyzer(path, cancelled) : std::nullopt;
            wasCancelled = cancelled && cancelled();
        } catch (...) {
            result = std::nullopt;
            wasCancelled = cancelled && cancelled();
        }
        if (wasCancelled) {
            std::lock_guard lock(m_mutex);
            m_tasks.erase(key);
            m_order.removeAll(key);
            promise.set_value(std::nullopt);
            return std::nullopt;
        }
        promise.set_value(std::move(result));
    }
    return task.get();
}

std::optional<NormalizedCrop> analyzeCameraLetterbox(const QString &path,
                                                     const std::function<bool()> &cancelled) {
    if ((cancelled && cancelled()) || !QFileInfo(path).isFile())
        return std::nullopt;
    ComApartment apartment;
    const auto probe = MediaAnalyzer::probe(path);
    const double duration = probe.assetDuration;
    if ((cancelled && cancelled()) || !std::isfinite(duration) || duration <= .2 || !probe.video)
        return std::nullopt;
    const auto &m = probe.video->transform;
    const QTransform transform(m[0], m[1], m[2], m[3], 0, 0);
    QVector<NormalizedCrop> candidates;
    try {
        VideoReader reader(path);
        if (cancelled)
            reader.setInterruption(cancelled);
        for (const double fraction : CameraLetterboxAnalysis::samplingFractions()) {
            if (cancelled && cancelled())
                return std::nullopt;
            const auto frame = reader.frameAt(duration * fraction);
            if (!frame)
                continue;
            QImage image = transform.isIdentity()
                               ? frame->image
                               : frame->image.transformed(transform, Qt::SmoothTransformation);
            // AVAssetImageGenerator.maximumSize (640 x 640) only scales down.
            if (image.width() > 640 || image.height() > 640)
                image = image.scaled(640, 640, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (const auto bounds = CameraLetterboxAnalysis::contentBounds(image))
                candidates.push_back(*bounds);
        }
    } catch (const VideoReaderInterrupted &) {
        return std::nullopt;
    } catch (const winrt::hresult_error &) {
        // An undecodable camera keeps its full frame, as a failed image request does.
    } catch (const std::exception &) {
        // An undecodable camera keeps its full frame, as a failed image request does.
    } catch (...) {
        // An undecodable camera keeps its full frame, as a failed image request does.
    }
    if (cancelled && cancelled())
        return std::nullopt;
    return CameraLetterboxAnalysis::stableCrop(candidates);
}

MicrophoneLoudnessCache::MicrophoneLoudnessCache(Analyzer analyzer, int limit)
    : m_analyzer([fn = std::move(analyzer)](const QString &path, const std::function<bool()> &) {
          MicrophoneAudioAnalysis r;
          r.calibrationGain = fn ? fn(path) : 1.0f;
          return r;
      }),
      m_limit(std::max(limit, 1)) {}

MicrophoneLoudnessCache::MicrophoneLoudnessCache(FullAnalyzer analyzer, int limit)
    : m_analyzer([fn = std::move(analyzer)](const QString &path, const std::function<bool()> &) {
          return fn ? fn(path) : MicrophoneAudioAnalysis{};
      }),
      m_limit(std::max(limit, 1)) {}

MicrophoneLoudnessCache::MicrophoneLoudnessCache(CancellableFullAnalyzer analyzer, int limit)
    : m_analyzer(std::move(analyzer)), m_limit(std::max(limit, 1)) {}

MicrophoneLoudnessCache &MicrophoneLoudnessCache::shared() {
    static MicrophoneLoudnessCache cache{CancellableFullAnalyzer{
        [](const QString &path, const std::function<bool()> &cancelled) {
            return analyzeMicrophoneAudio(path, cancelled);
        }}};
    return cache;
}

MicrophoneAudioAnalysis
MicrophoneLoudnessCache::analysis(const QString &path, const std::function<bool()> &cancelled) {
    if (cancelled && cancelled())
        return MicrophoneAudioAnalysis{};
    const QString key = versionKey(path);
    std::shared_future<MicrophoneAudioAnalysis> task;
    std::promise<MicrophoneAudioAnalysis> promise;
    bool owner = false;
    {
        std::lock_guard lock(m_mutex);
        if (const auto found = m_tasks.find(key); found != m_tasks.end()) {
            task = found->second;
        } else {
            task = promise.get_future().share();
            m_tasks.emplace(key, task);
            m_order.push_back(key);
            if (m_order.size() > m_limit)
                m_tasks.erase(m_order.takeFirst());
            owner = true;
        }
    }
    if (owner) {
        MicrophoneAudioAnalysis value;
        bool wasCancelled = false;
        try {
            value = m_analyzer ? m_analyzer(path, cancelled) : MicrophoneAudioAnalysis{};
            if (!std::isfinite(value.calibrationGain) || value.calibrationGain < 1.0f)
                value.calibrationGain = 1.0f;
            wasCancelled = cancelled && cancelled();
        } catch (...) {
            value = MicrophoneAudioAnalysis{};
            wasCancelled = cancelled && cancelled();
        }
        if (wasCancelled) {
            std::lock_guard lock(m_mutex);
            m_tasks.erase(key);
            m_order.removeAll(key);
            promise.set_value(MicrophoneAudioAnalysis{});
            return MicrophoneAudioAnalysis{};
        }
        promise.set_value(std::move(value));
    }
    return task.get();
}

float MicrophoneLoudnessCache::gain(const QString &path, const std::function<bool()> &cancelled) {
    return analysis(path, cancelled).calibrationGain;
}

QVector<std::pair<double, double>>
MicrophoneLoudnessCache::speechRanges(const QString &path, const std::function<bool()> &cancelled) {
    return analysis(path, cancelled).speechRanges;
}

MicrophoneAudioAnalysis analyzeMicrophoneAudio(const QString &path,
                                               const std::function<bool()> &cancelled) {
    MicrophoneAudioAnalysis out;
    if ((cancelled && cancelled()) || !QFileInfo(path).isFile())
        return out;
    ComApartment apartment;
    try {
        MediaFoundationAudioSource source(path, AudioLoudnessAnalyzer::analysisSampleRate, 2);
        source.seek(0.0);
        AudioLoudnessAnalyzer::Meter meter;
        std::vector<float> chunk(size_t(AudioLoudnessAnalyzer::hopFrames) * 2);
        while (true) {
            if (cancelled && cancelled())
                return MicrophoneAudioAnalysis{};
            const int frames = source.read(chunk.data(), AudioLoudnessAnalyzer::hopFrames);
            if (frames <= 0)
                break;
            meter.consumeInterleavedStereo(chunk.data(), frames);
        }
        if (cancelled && cancelled())
            return MicrophoneAudioAnalysis{};
        out.calibrationGain = meter.profile().calibrationGain;
        out.speechRanges = SpeechActivityDetector::detectFromHopEnergies(
            meter.hopEnergies(),
            double(AudioLoudnessAnalyzer::hopFrames) / double(AudioLoudnessAnalyzer::analysisSampleRate));
        return out;
    } catch (const winrt::hresult_error &) {
        return out;
    } catch (const std::exception &) {
        return out;
    } catch (...) {
        return out;
    }
}

float analyzeMicrophoneCalibrationGain(const QString &path,
                                       const std::function<bool()> &cancelled) {
    return analyzeMicrophoneAudio(path, cancelled).calibrationGain;
}

EditorPreparedMediaPayload prepareTimelinePreviewMedia(const EditorMediaRequest &request,
                                                       const std::function<bool()> &cancelled,
                                                       CameraLetterboxAnalysisCache &letterbox,
                                                       MicrophoneLoudnessCache &loudness) {
    using K = TimelinePreviewMediaError::Kind;
    if (!exists(request.source))
        throw TimelinePreviewMediaError(K::missingPrimaryRecording);
    const auto sourceProbe = MediaAnalyzer::probe(request.source->path);
    const auto source = requiredTrack(sourceProbe, true, "主录屏");
    checkCancellation(cancelled);
    const auto &manifest = request.mediaManifest;
    std::optional<QString> cameraPath, microphonePath;
    if (manifest && manifest->camera) {
        if (!exists(request.camera))
            throw TimelinePreviewMediaError(K::missingDeclaredMedia, "摄像头");
        cameraPath = request.camera->path;
    }
    if (manifest && manifest->microphone) {
        if (!exists(request.microphone))
            throw TimelinePreviewMediaError(K::missingDeclaredMedia, "麦克风");
        microphonePath = request.microphone->path;
    }
    // The crop samples nine decoded frames and loudness scans the mic track;
    // run both beside the metadata reads so opening waits for the slowest branch.
    std::future<std::optional<NormalizedCrop>> crop;
    if (cameraPath)
        crop = std::async(std::launch::async, [&letterbox, path = *cameraPath, cancelled] {
            return letterbox.value(path, cancelled);
        });
    std::future<float> micCalibration;
    if (microphonePath)
        micCalibration =
            std::async(std::launch::async, [&loudness, path = *microphonePath, cancelled] {
                return loudness.gain(path, cancelled);
            });
    const auto sourceAudio = optionalTrack(sourceProbe, false, "系统声音");
    std::optional<MediaFileProbe> cameraProbe, microphoneProbe;
    std::optional<LoadedTrack> camera, microphone;
    if (cameraPath) {
        cameraProbe = MediaAnalyzer::probe(*cameraPath);
        camera = requiredTrack(*cameraProbe, true, "摄像头");
    }
    if (microphonePath) {
        microphoneProbe = MediaAnalyzer::probe(*microphonePath);
        microphone = requiredTrack(*microphoneProbe, false, "麦克风");
    }
    const std::optional<NormalizedCrop> cameraContentCrop =
        crop.valid() ? crop.get() : std::nullopt;
    const float microphoneCalibrationGain = micCalibration.valid() ? micCalibration.get() : 1.0f;
    checkCancellation(cancelled);
    QHash<QString, double> extraDurations;
    QHash<QString, const RecordingSource *> sourceMap;
    for (const auto &s : request.additionalSources) {
        double dur = s.duration;
        if (dur <= 0.01) {
            const QString p = ProjectMediaExchange::resolvePackageMediaPath(
                request.packagePath, s.media.screen.relativePath);
            if (QFileInfo::exists(p)) {
                const auto pr = MediaAnalyzer::probe(p);
                if (pr.video && pr.video->timeRange && pr.video->timeRange->duration > 0.01)
                    dur = pr.video->timeRange->duration;
                else if (pr.assetDuration > 0.01)
                    dur = pr.assetDuration;
            }
        }
        if (dur > 0.01)
            extraDurations.insert(s.id, dur);
        sourceMap.insert(s.id, &s);
    }
    ProjectTimelineMediaPlan plan(
        request.sourceSequence.segments, manifest, source.timeRange,
        sourceAudio ? std::optional(sourceAudio->timeRange) : std::nullopt,
        camera ? std::optional(camera->timeRange) : std::nullopt,
        microphone ? std::optional(microphone->timeRange) : std::nullopt, request.pointerEvents,
        extraDurations);
    QHash<QString, QString> segScreenPaths, segCamPaths, segMicPaths;
    for (const auto &seg : plan.timeline.segments()) {
        if (seg.isExternalMedia()) {
            segScreenPaths.insert(
                seg.id, ProjectMediaExchange::resolvePackageMediaPath(request.packagePath,
                                                                      seg.mediaPath));
        } else if (const auto *src = sourceMap.value(seg.sourceId, nullptr)) {
            segScreenPaths.insert(
                seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                            request.packagePath, src->media.screen.relativePath));
            if (src->media.camera)
                segCamPaths.insert(seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                               request.packagePath,
                                               src->media.camera->relativePath));
            if (src->media.microphone)
                segMicPaths.insert(seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                               request.packagePath,
                                               src->media.microphone->relativePath));
        }
    }
    auto applyOverrides = [](TimelineMediaPlan &p, const QHash<QString, QString> &paths) {
        for (auto &slice : p.mutableSlices()) {
            if (const auto it = paths.constFind(slice.segmentId); it != paths.cend())
                slice.sourcePathOverride = it.value();
        }
    };
    applyOverrides(plan.primary, segScreenPaths);
    if (plan.systemAudio)
        applyOverrides(*plan.systemAudio, segScreenPaths);
    if (plan.camera)
        applyOverrides(*plan.camera, segCamPaths);
    if (plan.microphone)
        applyOverrides(*plan.microphone, segMicPaths);
    auto composition = buildTimelineComposition(
        plan, source.timeRange, sourceAudio ? std::optional(sourceAudio->timeRange) : std::nullopt,
        camera ? std::optional(camera->timeRange) : std::nullopt,
        microphone ? std::optional(microphone->timeRange) : std::nullopt);
    EditorMediaInventories inventories{
        inventory(sourceProbe.assetDuration, source, sourceAudio),
        inventory(cameraProbe ? cameraProbe->assetDuration : 0, camera, std::nullopt),
        inventory(microphoneProbe ? microphoneProbe->assetDuration : 0, std::nullopt, microphone)};
    return {std::move(plan), inventories, source.displaySize.value_or(QSizeF(1920, 1080)),
            CameraLetterboxAnalysis::croppedDisplaySize(camera ? camera->displaySize : std::nullopt,
                                                        cameraContentCrop),
            cameraContentCrop, std::move(composition), true, microphoneCalibrationGain};
}
} // namespace dogsc
