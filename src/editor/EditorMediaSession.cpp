#include "EditorMediaSession.h"
#include "TimelineFilmstrip.h"
#include "storage/ProjectMediaExchange.h"
#include <QFutureWatcher>
#include <QtConcurrent>
#include <cmath>
namespace dogsc {
namespace {
constexpr int filmstripFrameLimit = 160;
qint64 timeValue(double seconds) {
    return std::llround(seconds * 600);
}
QFuture<std::optional<QImage>> noPicture() {
    return QtFuture::makeReadyValueFuture(std::optional<QImage>());
}
// EditorPlaybackClockPolicy.clampedTime
double clampedTime(double time, double duration) {
    if (!std::isfinite(time))
        return 0;
    return std::min(std::max(time, 0.0), std::max(duration, 0.0));
}
// Camera file identity is carried by `camera`; only its declaration/presence
// is structural here. Timing fields go through the camera-only update path.
bool manifestMatchesForPreparation(const std::optional<MediaManifest> &lhs,
                                   const std::optional<MediaManifest> &rhs) {
    if (!lhs && !rhs)
        return true;
    if (!lhs || !rhs)
        return false;
    const auto cameraPath = [](const MediaManifest &m) {
        return m.camera ? std::optional(m.camera->relativePath) : std::nullopt;
    };
    return lhs->screen == rhs->screen && lhs->microphone == rhs->microphone &&
           lhs->pointerEvents == rhs->pointerEvents && cameraPath(*lhs) == cameraPath(*rhs);
}
struct PreparationResult {
    std::optional<EditorPreparedMediaPayload> payload;
    bool cancelled = false;
    QString error;
};
} // namespace

bool EditorMediaRequest::operator==(const EditorMediaRequest &other) const {
    return editorSessionID == other.editorSessionID && source == other.source &&
           camera == other.camera && microphone == other.microphone &&
           sourceSequence == other.sourceSequence &&
           manifestMatchesForPreparation(mediaManifest, other.mediaManifest) &&
           pointerEvents == other.pointerEvents && packagePath == other.packagePath &&
           additionalSources == other.additionalSources;
}

bool EditorMediaRequest::matchesPreparationManifest(
    const std::optional<MediaManifest> &manifest) const {
    return manifestMatchesForPreparation(mediaManifest, manifest);
}

bool EditorMediaRequest::canReuseSourceTracks(const EditorMediaRequest &other) const {
    if (editorSessionID != other.editorSessionID || source != other.source ||
        camera != other.camera || microphone != other.microphone ||
        packagePath != other.packagePath || additionalSources != other.additionalSources)
        return false;
    const bool hasCam = mediaManifest && mediaManifest->camera.has_value();
    const bool otherHasCam = other.mediaManifest && other.mediaManifest->camera.has_value();
    const bool hasMic = mediaManifest && mediaManifest->microphone.has_value();
    const bool otherHasMic = other.mediaManifest && other.mediaManifest->microphone.has_value();
    if (hasCam != otherHasCam || hasMic != otherHasMic)
        return false;
    const auto versionMatchesOnDisk = [](const std::optional<EditorMediaInput> &input) {
        return !input || input->version == EditorMediaFileVersion::read(input->path);
    };
    return versionMatchesOnDisk(source) && versionMatchesOnDisk(camera) &&
           versionMatchesOnDisk(microphone);
}

EditorMediaRequest
EditorMediaRequest::updatingMediaManifest(std::optional<MediaManifest> manifest) const {
    auto copy = *this;
    copy.mediaManifest = std::move(manifest);
    return copy;
}

EditorMediaSession::EditorMediaSession(Preparation preparation, QObject *parent)
    : EditorMediaSession(std::move(preparation), {}, parent) {}

EditorMediaSession::EditorMediaSession(Preparation preparation,
                                       EditorThumbnailDecoderFactory thumbnails, QObject *parent)
    : QObject(parent), m_preparation(std::move(preparation)) {
    if (thumbnails) {
        m_thumbnailDecoder = std::make_shared<EditorMediaThumbnailDecoder>(thumbnails);
        m_filmstripDecoder = std::make_shared<EditorMediaThumbnailDecoder>(
            thumbnails, filmstripFrameLimit, std::chrono::seconds(10));
    }
    // Queued requests wait for the decoder's two permits on these threads, not
    // on the shared pool used by preparation and waveform analysis.
    m_thumbnailPool.setMaxThreadCount(6);
}

EditorMediaSession::~EditorMediaSession() {
    if (m_cancelled)
        m_cancelled->store(true);
    m_alive->store(false);
    if (m_thumbnailDecoder)
        m_thumbnailDecoder->invalidate();
    if (m_filmstripDecoder)
        m_filmstripDecoder->invalidate();
    m_thumbnailPool.waitForDone();
}

QFuture<std::optional<QImage>> EditorMediaSession::thumbnail(double outputTime,
                                                             QSizeF maximumSize,
                                                             std::function<bool()> cancelled) {
    const auto &media = prepared();
    if (!media || !m_thumbnailDecoder || !media->request.source)
        return noPicture();
    const quint64 expectedGeneration = media->generation;
    // Windows has no primary AVComposition: the output time is resolved
    // through the primary plan to the recording's own clock. The composition's
    // end time shows the last picture, so the end is sampled just inside it.
    const auto &plan = media->plan();
    const double duration = media->outputDuration();
    const double time =
        std::min(clampedTime(outputTime, duration), std::max(duration - 1e-6, 0.0));
    const auto sourceTime = plan.primary.sourceTime(time);
    if (!sourceTime)
        return noPicture();
    const double assetTime = *sourceTime + plan.primarySourceTimeOffset;
    const auto decoder = m_thumbnailDecoder;
    const auto alive = m_alive;
    const QString path = media->request.source->path;
    return QtConcurrent::run(&m_thumbnailPool,
                             [decoder, alive, path, expectedGeneration, assetTime, maximumSize,
                              cancelled]() -> std::optional<QImage> {
                                 const std::function<bool()> stop = [&] {
                                     return !alive->load() || (cancelled && cancelled());
                                 };
                                 try {
                                     return decoder->image(path, expectedGeneration, assetTime,
                                                           maximumSize, 0, stop);
                                 } catch (...) {
                                     return std::nullopt;
                                 }
                             })
        .then(this, [this, expectedGeneration, cancelled](std::optional<QImage> image) {
            if ((cancelled && cancelled()) || !prepared() ||
                prepared()->generation != expectedGeneration)
                return std::optional<QImage>();
            return image;
        });
}

QFuture<std::optional<QImage>> EditorMediaSession::filmstripThumbnail(
    double sourceTime, double tolerance, std::function<bool()> cancelled) {
    const auto &media = prepared();
    if ((cancelled && cancelled()) || !std::isfinite(sourceTime) || sourceTime < 0 || !media ||
        !media->request.source || !m_filmstripDecoder)
        return noPicture();
    const quint64 expectedGeneration = media->generation;
    const auto input = *media->request.source;
    if (m_filmstripInput != input) {
        m_filmstripInput = input;
        m_filmstripFrames.clear();
        m_filmstripFrameOrder.clear();
        ++m_filmstripSourceGeneration;
    }
    const quint64 sourceGeneration = m_filmstripSourceGeneration;
    const double assetTime = sourceTime + media->plan().primarySourceTimeOffset;
    const auto decoder = m_filmstripDecoder;
    const auto alive = m_alive;
    return QtConcurrent::run(&m_thumbnailPool,
                             [decoder, alive, path = input.path, sourceGeneration, assetTime,
                              tolerance, cancelled]() -> std::optional<QImage> {
                                 const std::function<bool()> stop = [&] {
                                     return !alive->load() || (cancelled && cancelled());
                                 };
                                 try {
                                     return decoder->image(path, sourceGeneration, assetTime,
                                                           TimelineFilmstrip::decodeSize,
                                                           tolerance, stop);
                                 } catch (...) {
                                     return std::nullopt;
                                 }
                             })
        .then(this, [this, input, sourceGeneration, expectedGeneration, assetTime,
                     cancelled](std::optional<QImage> image) -> std::optional<QImage> {
            if (!image || (cancelled && cancelled()) || m_filmstripInput != input ||
                m_filmstripSourceGeneration != sourceGeneration || !prepared() ||
                prepared()->request.source != input)
                return std::nullopt;
            const qint64 key = timeValue(assetTime);
            m_filmstripFrames.insert(key, *image);
            m_filmstripFrameOrder.removeAll(key);
            m_filmstripFrameOrder.push_back(key);
            if (m_filmstripFrameOrder.size() > filmstripFrameLimit)
                m_filmstripFrames.remove(m_filmstripFrameOrder.takeFirst());
            if (prepared()->generation != expectedGeneration)
                return std::nullopt;
            return image;
        });
}

QHash<qint64, QImage> EditorMediaSession::filmstripCachedFrames(double sourceStart,
                                                                double sourceDuration) const {
    const auto &media = prepared();
    if (!std::isfinite(sourceStart) || !std::isfinite(sourceDuration) || sourceDuration <= 0 ||
        !media || !media->request.source || m_filmstripInput != media->request.source)
        return {};
    const double offset = media->plan().primarySourceTimeOffset;
    if (!std::isfinite(offset))
        return {};
    // Cache keys are original asset times, so a new trim/offset maps correctly.
    const qint64 offsetValue = timeValue(offset);
    QHash<qint64, QImage> frames;
    for (auto it = m_filmstripFrames.cbegin(); it != m_filmstripFrames.cend(); ++it) {
        const qint64 sourceTime = it.key() - offsetValue;
        const double time = double(sourceTime) / 600;
        if (time >= sourceStart && time < sourceStart + sourceDuration)
            frames.insert(sourceTime, it.value());
    }
    return frames;
}

const std::optional<EditorPreparedMedia> &EditorMediaSession::prepared() const {
    return m_ready ? m_ready : m_lastReady;
}

EditorMediaInventories EditorMediaSession::inventories() const {
    return prepared() ? prepared()->payload->inventories : EditorMediaInventories{};
}

QSizeF EditorMediaSession::sourceDisplaySize() const {
    return prepared() ? prepared()->payload->sourceDisplaySize : QSizeF(1920, 1080);
}

std::optional<QSizeF> EditorMediaSession::cameraDisplaySize() const {
    return prepared() ? prepared()->payload->cameraDisplaySize : std::nullopt;
}

std::optional<NormalizedCrop> EditorMediaSession::cameraContentCrop() const {
    return prepared() ? prepared()->payload->cameraContentCrop : std::nullopt;
}

const ProjectTimelineMediaPlan *EditorMediaSession::mediaPlan() const {
    return prepared() ? &prepared()->plan() : nullptr;
}

double EditorMediaSession::outputDuration() const {
    return prepared() ? prepared()->outputDuration() : 0;
}

QString EditorMediaSession::errorMessage() const {
    return m_lifecycle == EditorMediaLifecycle::failed ? m_failure : QString();
}

void EditorMediaSession::setState(EditorMediaLifecycle lifecycle, quint64 generation) {
    m_lifecycle = lifecycle;
    m_stateGeneration = generation;
    if (lifecycle != EditorMediaLifecycle::ready)
        m_ready.reset();
    emit stateChanged();
}

void EditorMediaSession::prepare(const EditorMediaRequest &request) {
    if (m_currentRequest == request && (m_lifecycle == EditorMediaLifecycle::preparing ||
                                        m_lifecycle == EditorMediaLifecycle::ready))
        return;
    // A newer request supersedes the running one, like a replaced SwiftUI task.
    if (m_cancelled)
        m_cancelled->store(true);
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    const quint64 generation = ++m_generation;
    ++m_cameraTimingGeneration;
    m_currentRequest = request;
    setState(EditorMediaLifecycle::preparing, generation);

    auto *watcher = new QFutureWatcher<PreparationResult>(this);
    connect(watcher, &QFutureWatcher<PreparationResult>::finished, this,
            [this, watcher, generation, request] {
                const auto result = watcher->result();
                watcher->deleteLater();
                if (m_generation != generation || m_currentRequest != request)
                    return;
                if (result.cancelled) {
                    m_currentRequest.reset();
                    setState(EditorMediaLifecycle::empty, generation);
                    return;
                }
                if (!result.payload) {
                    qWarning("media preparation failed generation=%llu error=%s",
                             static_cast<unsigned long long>(generation),
                             qUtf8Printable(result.error));
                    m_failure = result.error;
                    setState(EditorMediaLifecycle::failed, generation);
                    return;
                }
                EditorPreparedMedia media{
                    generation, request,
                    std::make_shared<const EditorPreparedMediaPayload>(*result.payload)};
                m_lastReady = media;
                m_ready = media;
                m_lifecycle = EditorMediaLifecycle::ready;
                m_stateGeneration = generation;
                emit stateChanged();
                if (m_latestCameraTiming)
                    updateCameraTiming(*m_latestCameraTiming);
            });
    const auto cancelled = m_cancelled;
    const auto preparation = m_preparation;
    std::shared_ptr<const EditorPreparedMediaPayload> reusablePrevious;
    if (m_lastReady && m_lastReady->payload && m_lastReady->payload->reusableSourceTracks &&
        m_lastReady->payload->inventories.source.videoTimeRange &&
        request.canReuseSourceTracks(m_lastReady->request)) {
        reusablePrevious = m_lastReady->payload;
    }
    watcher->setFuture(QtConcurrent::run([preparation, request, cancelled, reusablePrevious] {
        PreparationResult result;
        const std::function<bool()> isCancelled = [cancelled] { return cancelled->load(); };
        try {
            if (reusablePrevious && reusablePrevious->inventories.source.videoTimeRange) {
                const auto &inv = reusablePrevious->inventories;
                QHash<QString, double> extraDurations;
                QHash<QString, const RecordingSource *> sourceMap;
                for (const auto &s : request.additionalSources) {
                    if (s.duration > 0)
                        extraDurations.insert(s.id, s.duration);
                    sourceMap.insert(s.id, &s);
                }
                ProjectTimelineMediaPlan plan(request.sourceSequence.segments, request.mediaManifest,
                                              *inv.source.videoTimeRange, inv.source.audioTimeRange,
                                              inv.camera.videoTimeRange,
                                              inv.microphone.audioTimeRange, request.pointerEvents,
                                              extraDurations);
                // Populate per-segment source path overrides for multi-recording / external media.
                QHash<QString, QString> segScreenPaths, segCamPaths, segMicPaths;
                for (const auto &seg : plan.timeline.segments()) {
                    if (seg.isExternalMedia()) {
                        segScreenPaths.insert(
                            seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                        request.packagePath, seg.mediaPath));
                    } else if (const auto *src = sourceMap.value(seg.sourceId, nullptr)) {
                        segScreenPaths.insert(
                            seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                        request.packagePath, src->media.screen.relativePath));
                        if (src->media.camera)
                            segCamPaths.insert(
                                seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                            request.packagePath, src->media.camera->relativePath));
                        if (src->media.microphone)
                            segMicPaths.insert(
                                seg.id, ProjectMediaExchange::resolvePackageMediaPath(
                                            request.packagePath,
                                            src->media.microphone->relativePath));
                    }
                }
                auto applyOverrides = [](TimelineMediaPlan &p,
                                         const QHash<QString, QString> &paths) {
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
                    plan, *inv.source.videoTimeRange, inv.source.audioTimeRange,
                    inv.camera.videoTimeRange, inv.microphone.audioTimeRange);
                if (isCancelled()) {
                    result.cancelled = true;
                } else {
                    auto rebuilt = *reusablePrevious;
                    rebuilt.plan = std::move(plan);
                    rebuilt.composition = std::move(composition);
                    result.payload = std::move(rebuilt);
                }
                return result;
            }
            auto payload = preparation(request, isCancelled);
            if (isCancelled())
                result.cancelled = true;
            else
                result.payload = std::move(payload);
        } catch (const EditorMediaPreparationCancelled &) {
            result.cancelled = true;
        } catch (const std::exception &error) {
            result.error = QString::fromUtf8(error.what());
        } catch (...) {
            result.error = "媒体准备失败。";
        }
        return result;
    }));
}

void EditorMediaSession::updateCameraTiming(const EditorCameraTimingRequest &request) {
    m_latestCameraTiming = request;
    if (!m_lastReady || request.editorSessionID != m_lastReady->request.editorSessionID)
        return;
    const auto ready = *m_lastReady;
    const auto &manifest = ready.request.mediaManifest;
    const auto readyCamera = manifest ? manifest->camera : std::nullopt;
    const auto relative = [](const std::optional<MediaReference> &reference) {
        return reference ? std::optional(reference->relativePath) : std::nullopt;
    };
    if (ready.request.sourceSequence != request.sourceSequence ||
        relative(readyCamera) != relative(request.cameraReference) ||
        readyCamera == request.cameraReference)
        return;
    const quint64 generation = ++m_cameraTimingGeneration;
    const auto &inventories = ready.payload->inventories;
    if (!inventories.source.videoTimeRange)
        return;
    auto updatedManifest = manifest;
    if (updatedManifest)
        updatedManifest->camera = request.cameraReference;
    try {
        ProjectTimelineMediaPlan plan(request.sourceSequence.segments, updatedManifest,
                                      *inventories.source.videoTimeRange,
                                      inventories.source.audioTimeRange,
                                      inventories.camera.videoTimeRange,
                                      inventories.microphone.audioTimeRange,
                                      ready.request.pointerEvents);
        if (generation != m_cameraTimingGeneration || !m_lastReady ||
            m_lastReady->generation != ready.generation)
            return;
        auto payload = *ready.payload;
        if (payload.composition)
            payload.composition->camera =
                buildTimelineCameraComposition(plan.camera, inventories.camera.videoTimeRange);
        payload.plan = std::move(plan);
        EditorPreparedMedia updated{ready.generation,
                                    ready.request.updatingMediaManifest(updatedManifest),
                                    std::make_shared<const EditorPreparedMediaPayload>(payload)};
        m_lastReady = updated;
        m_ready = updated;
        m_lifecycle = EditorMediaLifecycle::ready;
        m_stateGeneration = ready.generation;
        m_cameraTimingError.clear();
        ++m_cameraTimingRevision;
        emit stateChanged();
        emit cameraTimingChanged();
    } catch (const std::exception &error) {
        if (generation != m_cameraTimingGeneration)
            return;
        m_cameraTimingError = QString::fromUtf8(error.what());
        emit cameraTimingChanged();
    }
}

void EditorMediaSession::invalidate() {
    ++m_generation;
    ++m_cameraTimingGeneration;
    if (m_cancelled)
        m_cancelled->store(true);
    m_cancelled.reset();
    m_currentRequest.reset();
    m_lastReady.reset();
    m_latestCameraTiming.reset();
    m_cameraTimingError.clear();
    m_filmstripInput.reset();
    m_filmstripFrames.clear();
    m_filmstripFrameOrder.clear();
    ++m_filmstripSourceGeneration;
    if (m_thumbnailDecoder)
        m_thumbnailDecoder->invalidateAndWait();
    if (m_filmstripDecoder)
        m_filmstripDecoder->invalidateAndWait();
    setState(EditorMediaLifecycle::empty, 0);
}
} // namespace dogsc
