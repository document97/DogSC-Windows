#include "SharedPreviewSurface.h"
#include "editor/AppPreferences.h"
#include "platform/windows/CursorAssetLibrary.h"
#include "storage/ProjectMediaExchange.h"
#include <QMetaObject>
#include <QSet>
#include <limits>
#include <objbase.h>
namespace dogsc {
namespace {
bool sameImage(const std::optional<QImage> &a, const std::optional<QImage> &b) {
    if (a.has_value() != b.has_value())
        return false;
    return !a || a->cacheKey() == b->cacheKey();
}
bool sameImages(const QHash<QString, QImage> &a, const QHash<QString, QImage> &b) {
    if (a.size() != b.size())
        return false;
    for (auto it = b.cbegin(); it != b.cend(); ++it) {
        const auto found = a.constFind(it.key());
        if (found == a.cend() || found->cacheKey() != it->cacheKey())
            return false;
    }
    return true;
}
QImage rasterizedCursor(const QString &assetId, int width, int height) {
    const auto *asset = CursorAssetLibrary::resolvedAsset(assetId);
    return asset ? asset->rasterizedPixelImage(width, height) : QImage();
}
} // namespace

SharedPreviewSurface::SharedPreviewSurface(SharedPreviewRenderBackend &backend, QObject *parent)
    : QObject(parent), m_backend(backend), m_cursorOverlay(rasterizedCursor) {
    m_retirementWatchdog.setSingleShot(true);
    connect(&m_wallpaperVideo, &PreviewWallpaperVideoPlayback::frameAvailable, this,
            [this] { renderCurrentFrame(); });
}

SharedPreviewSurface::~SharedPreviewSurface() {
    clearOverlayCaches();
}

void SharedPreviewSurface::configurePlayback(EditorPlaybackController *controller,
                                             SharedPreviewPlaybackFrameProvider provider) {
    if (m_playbackController != controller) {
        if (m_playbackController)
            disconnect(m_playbackController, nullptr, this, nullptr);
        m_playbackController = controller;
        if (controller)
            connect(controller, &EditorPlaybackController::stateChanged, this,
                    [this] { updatePlaybackState(); });
    }
    m_frameProvider = std::move(provider);
    updatePlaybackState();
}

void SharedPreviewSurface::invalidate() {
    m_transitionRevision++;
    m_retirementWatchdog.stop();
    m_isAwaitingResumedFrame = false;
    m_isSuspended = true;
    m_backend.startDisplayLink(false);
    if (m_playbackController)
        disconnect(m_playbackController, nullptr, this, nullptr);
    m_playbackController = nullptr;
    m_frameProvider = {};
    m_screenOutput.reset();
    m_cameraOutput.reset();
    m_pausedScreenImage.reset();
    m_pausedCameraImage.reset();
    m_screenFrame.reset();
    m_screenGpuFrame.reset();
    m_cameraFrame.reset();
    m_cameraGpuFrame.reset();
    m_screenFrameTime.reset();
    m_cameraFrameTime.reset();
    m_cameraFrameMediaGeneration.reset();
    m_cameraFrameDiscontinuityID.reset();
    m_wallpaperImage.reset();
    m_wallpaperFrame.reset();
    m_wallpaperGpuFrame.reset();
    m_wallpaperVideoPath.clear();
    m_wallpaperVideoHasLiveFrame = false;
    m_wallpaperVideo.invalidate();
    m_stickerImages.clear();
    clearOverlayCaches();
    m_packagePath.clear();
    ++m_wallpaperRevision;
    m_cursorFrame.reset();
    m_cursorAssetId.reset();
    m_cursorOverlay.reset();
    m_backend.updateCursorOverlay({});
    m_renderPlan.reset();
    m_semanticScene.reset();
    m_effectPrewarmPlans.clear();
    m_lastSubmittedPrewarmPlans.clear();
    m_colorContract.reset();
    ++m_renderGeneration;
    m_presentationEpochIdentity = {};
    ++m_presentationEpochID;
    m_renderDirty = false;
    m_renderInFlightCount = 0;
    m_lastSubmittedSignature.reset();
    m_lastAppliedIncludesCamera = false;
    m_lastAppliedIncludesScreen = false;
    suspendPreviewSurface();
    // Closing the editor must not leave full-canvas textures resident behind
    // another window: drop render-queue caches after all enqueued work.
    m_backend.clearCaches();
}

int SharedPreviewSurface::videoOverlayCachedFrameCount() const {
    int total = 0;
    for (auto it = m_videoOverlayReaders.cbegin(); it != m_videoOverlayReaders.cend(); ++it) {
        std::lock_guard lock(it.value()->mutex);
        total += int(it.value()->frameBuckets.size());
    }
    return total;
}

void SharedPreviewSurface::clearOverlayCaches() {
    m_videoOverlayReaders.clear();
}

void SharedPreviewSurface::setViewGeometry(QSizeF bounds, double backingScale) {
    const bool changed = bounds != m_viewBounds || backingScale != m_backingScale;
    m_viewBounds = bounds;
    m_backingScale = backingScale > 0 ? backingScale : 1;
    if (changed)
        renderCurrentFrame();
}

void SharedPreviewSurface::displayLinkDidFire(double targetTimestamp) {
    if (!m_playbackController || !m_playbackController->isPlaying() || !m_frameProvider)
        return;
    const auto tick = m_playbackController->renderTick(std::nullopt, targetTimestamp);
    if (!tick)
        return;
    // The visible frame gets this display budget first; the native playhead
    // then moves from the same clock sample.
    const auto frame = m_frameProvider(*tick);
    applyFrameContract(tick, false, frame.renderPlan, frame.semanticScene, {});
    renderCurrentFrame(targetTimestamp);
    if (m_playbackController)
        m_playbackController->flushDeferredTimelineNotification();
}

void SharedPreviewSurface::update(const SharedPreviewInputs &in) {
    if (m_screenOutput != in.screenOutput) {
        // A ripple edit replaces the output before its decoder owns a frame:
        // keep the last picture visible until the replacement publishes one.
        m_screenOutput = in.screenOutput;
        m_screenFrameTime.reset();
        ++m_contentRevision;
    }
    if (m_cameraOutput != in.cameraOutput) {
        m_cameraOutput = in.cameraOutput;
        m_cameraFrameTime.reset();
        ++m_contentRevision;
    }
    if (!sameImage(m_pausedScreenImage, in.pausedScreenImage)) {
        if (in.pausedScreenImage && !in.pausedScreenImage->isNull()) {
            m_screenFrame = in.pausedScreenImage;
            m_screenGpuFrame.reset();
        }
        m_pausedScreenImage = in.pausedScreenImage;
        ++m_contentRevision;
    }
    if (!sameImage(m_pausedCameraImage, in.pausedCameraImage)) {
        if (in.pausedCameraImage && !in.pausedCameraImage->isNull()) {
            m_cameraFrame = in.pausedCameraImage;
            m_cameraGpuFrame.reset();
            if (in.renderTick) {
                m_cameraFrameMediaGeneration = in.renderTick->mediaGeneration;
                m_cameraFrameDiscontinuityID = in.renderTick->discontinuityID;
            }
        }
        m_pausedCameraImage = in.pausedCameraImage;
        ++m_contentRevision;
    }
    if (!sameImage(m_wallpaperImage, in.wallpaperImage)) {
        m_wallpaperImage = in.wallpaperImage;
        if (m_wallpaperVideoPath.isEmpty() || !m_wallpaperVideoHasLiveFrame) {
            m_wallpaperFrame = in.wallpaperImage;
            m_wallpaperGpuFrame.reset();
        }
        ++m_wallpaperRevision;
        ++m_contentRevision;
    }
    if (m_wallpaperVideoPath != in.wallpaperVideoPath) {
        m_wallpaperVideoPath = in.wallpaperVideoPath;
        m_wallpaperVideoHasLiveFrame = false;
        m_wallpaperVideo.configure(in.wallpaperVideoPath);
        // The movie's cached poster stays visible while its decoder primes.
        m_wallpaperFrame = in.wallpaperImage;
        m_wallpaperGpuFrame.reset();
        ++m_wallpaperRevision;
        ++m_contentRevision;
    }
    if (!sameImages(m_stickerImages, in.stickerImages)) {
        m_stickerImages = in.stickerImages;
        ++m_contentRevision;
    }
    if (m_packagePath != in.packagePath) {
        m_packagePath = in.packagePath;
        clearOverlayCaches();
    }
    if (m_cameraContentCrop != in.cameraContentCrop ||
        m_suppressCameraContent != in.suppressCameraContent ||
        m_suppressScreenContent != in.suppressScreenContent)
        ++m_contentRevision;
    m_cameraContentCrop = in.cameraContentCrop;
    m_suppressCameraContent = in.suppressCameraContent;
    m_suppressScreenContent = in.suppressScreenContent;
    // Every playing path uses the same provider and grid; a newer native
    // tick is never rewound by a stale inspector/layout snapshot.
    if (!in.usesPausedFrame && in.renderTick && in.renderTick->isPlaying && m_frameProvider) {
        auto effective = *in.renderTick;
        if (m_renderTick && m_renderTick->isPlaying &&
            m_renderTick->mediaGeneration == effective.mediaGeneration &&
            m_renderTick->discontinuityID == effective.discontinuityID &&
            m_renderTick->outputTime > effective.outputTime)
            effective = *m_renderTick;
        const auto frame = m_frameProvider(effective);
        applyFrameContract(effective, false, frame.renderPlan, frame.semanticScene, {});
        renderCurrentFrame();
        return;
    }
    applyFrameContract(in.renderTick, in.usesPausedFrame, in.renderPlan, in.semanticScene,
                       in.effectPrewarmPlans);
    renderCurrentFrame();
}

void SharedPreviewSurface::applyFrameContract(const std::optional<EditorPlaybackRenderTick> &tick,
                                              bool usesPausedFrame, const FrameRenderPlan &plan,
                                              const FrameScene &scene,
                                              const QVector<FrameRenderPlan> &prewarm) {
    const auto generation = [](const std::optional<EditorPlaybackRenderTick> &t) {
        return t ? std::optional(t->mediaGeneration) : std::nullopt;
    };
    const auto discontinuity = [](const std::optional<EditorPlaybackRenderTick> &t) {
        return t ? std::optional(t->discontinuityID) : std::nullopt;
    };
    // PRE-003/PRE-005: a generation or discontinuity change keeps the last
    // valid frame until the replacement arrives (clearing it flashed black).
    if (generation(m_renderTick) != generation(tick) ||
        discontinuity(m_renderTick) != discontinuity(tick))
        ++m_contentRevision;
    if (m_colorContract != scene.color) {
        m_colorContract = scene.color;
        ++m_contentRevision;
    }
    m_renderTick = tick;
    m_wallpaperVideo.synchronize(tick);
    m_usesPausedFrame = usesPausedFrame;
    const PreviewPresentationEpoch next{generation(tick), discontinuity(tick),
                                        !usesPausedFrame && tick && tick->isPlaying};
    if (!(next == m_presentationEpochIdentity)) {
        m_presentationEpochIdentity = next;
        ++m_presentationEpochID;
    }
    m_renderPlan = plan;
    m_semanticScene = scene;
    m_effectPrewarmPlans.clear();
    for (const auto &prewarmPlan : prewarm)
        m_effectPrewarmPlans.push_back(SharedPreviewFramePipeline::rasterPlan(prewarmPlan));
}

std::optional<PlaybackVideoFrame> SharedPreviewSurface::decodedFrame(
    EditorPlaybackVideoOutput *output, double itemTime, std::optional<double> &lastTime,
    bool allowCachedFrame) {
    // The scene was evaluated from this exact controller tick: never sample
    // either transport clock independently.
    auto *windowsOutput = dynamic_cast<WindowsPlaybackVideoOutput *>(output);
    if (!windowsOutput || !std::isfinite(itemTime))
        return std::nullopt;
    const auto frame = windowsOutput->frame(itemTime);
    if (!frame)
        return std::nullopt;
    const bool isNew = !lastTime || *lastTime != frame->outputTime;
    if (!isNew && allowCachedFrame)
        return std::nullopt;
    lastTime = frame->outputTime;
    return frame;
}

void SharedPreviewSurface::setSurfaceVisible(bool visible) {
    if (m_surfaceVisible == visible)
        return;
    m_surfaceVisible = visible;
    m_backend.setSurfaceVisible(visible);
}

void SharedPreviewSurface::renderCurrentFrame(std::optional<double> presentationHostTime) {
    if (!m_renderDirty)
        m_renderDirtyPresentationHostTime.reset();
    if (m_isSuspended)
        return;
    if (!m_renderPlan || !m_semanticScene) {
        setSurfaceVisible(false);
        return;
    }
    const auto &plan = *m_renderPlan;
    const auto &scene = *m_semanticScene;
    const bool separatesCursor = SharedPreviewFramePipeline::canSeparateCursor(plan);
    m_backend.updateCursorOverlay(
        m_cursorOverlay.update(scene, separatesCursor, m_viewBounds, m_backingScale));

    // The compositor's larger cursor source is prepared only when the cursor
    // actually enters that backend (behind the camera or a focus effect).
    if (!separatesCursor) {
        const auto assetId = plan.scene.cursor
                                 ? std::optional(plan.scene.cursor->assetId)
                                 : (scene.cursor ? std::optional(scene.cursor->assetId)
                                                 : std::nullopt);
        if (assetId && (m_cursorAssetId != assetId || !m_cursorFrame)) {
            m_cursorAssetId = assetId;
            m_cursorFrame.reset();
            if (const auto *asset = CursorAssetLibrary::resolvedAsset(*assetId))
                if (const auto source = asset->renderSource())
                    m_cursorFrame = source->image;
            ++m_contentRevision;
        }
    }
    if (m_renderTick && m_screenOutput)
        if (auto decoded = decodedFrame(m_screenOutput.get(), m_renderTick->outputTime,
                                        m_screenFrameTime,
                                        m_screenFrame.has_value() || m_screenGpuFrame.has_value())) {
            if (decoded->gpuFrame && decoded->gpuFrame->isValid()) {
                m_screenGpuFrame = std::move(decoded->gpuFrame);
                m_screenFrame.reset();
            } else {
                m_screenFrame = std::move(decoded->image);
                m_screenGpuFrame.reset();
            }
            ++m_contentRevision;
        }
    if (m_renderTick && m_renderTick->cameraIsAvailable && m_cameraOutput)
        if (auto decoded = decodedFrame(m_cameraOutput.get(), m_renderTick->outputTime,
                                        m_cameraFrameTime,
                                        m_cameraFrame.has_value() || m_cameraGpuFrame.has_value())) {
            if (decoded->gpuFrame && decoded->gpuFrame->isValid()) {
                m_cameraGpuFrame = std::move(decoded->gpuFrame);
                m_cameraFrame.reset();
            } else {
                m_cameraFrame = std::move(decoded->image);
                m_cameraGpuFrame.reset();
            }
            m_cameraFrameMediaGeneration = m_renderTick->mediaGeneration;
            m_cameraFrameDiscontinuityID = m_renderTick->discontinuityID;
            ++m_contentRevision;
        }
    if (m_renderTick)
        if (auto frame = m_wallpaperVideo.copyWallpaperFrame(m_renderTick->outputTime)) {
            if (frame->gpuFrame && frame->gpuFrame->isValid()) {
                m_wallpaperGpuFrame = std::move(frame->gpuFrame);
                m_wallpaperFrame.reset();
            } else {
                m_wallpaperFrame = std::move(frame->image);
                m_wallpaperGpuFrame.reset();
            }
            m_wallpaperVideoHasLiveFrame = true;
            ++m_wallpaperRevision;
            ++m_contentRevision;
        }
    // An exact paused decode stays the live-output fallback: the controller
    // releases its picture at Play, and this bridges to the first resumed one.
    const bool hasPausedScreen = m_usesPausedFrame && m_pausedScreenImage &&
                                 !m_pausedScreenImage->isNull();
    if (hasPausedScreen) {
        m_screenFrame = m_pausedScreenImage;
        m_screenGpuFrame.reset();
    }
    std::optional<QImage> screen;
    std::optional<SharedGpuFrame> screenGpu;
    if (hasPausedScreen) {
        screen = m_pausedScreenImage;
    } else if (m_screenGpuFrame && m_screenGpuFrame->isValid()) {
        screenGpu = m_screenGpuFrame;
    } else {
        screen = m_screenFrame;
    }
    if (!screen && !screenGpu) {
        // A precise paused frame or the first output frame fills this soon.
        setSurfaceVisible(false);
        return;
    }
    std::optional<QImage> camera;
    std::optional<SharedGpuFrame> cameraGpu;
    if (!m_suppressCameraContent && m_renderTick && m_renderTick->cameraIsAvailable) {
        const auto &tick = *m_renderTick;
        if (m_usesPausedFrame && m_pausedCameraImage) {
            m_cameraFrame = m_pausedCameraImage;
            m_cameraGpuFrame.reset();
            m_cameraFrameMediaGeneration = tick.mediaGeneration;
            m_cameraFrameDiscontinuityID = tick.discontinuityID;
        }
        const bool hasCachedCamera = m_cameraFrame.has_value() || m_cameraGpuFrame.has_value();
        const bool cachedBelongs = PreviewCameraFrameContinuityPolicy::canUseCachedFrame(
            m_cameraFrameMediaGeneration, m_cameraFrameDiscontinuityID, tick.mediaGeneration,
            tick.discontinuityID, !tick.isPlaying);
        // When a timeline edit (segment delete / undo) bumps discontinuityID while paused,
        // keep showing the last valid camera frame from the same mediaGeneration until the
        // refreshed paused camera frame lands so the camera PiP does not flash black.
        const bool sameGeneration =
            m_cameraFrameMediaGeneration && *m_cameraFrameMediaGeneration == tick.mediaGeneration;
        const bool canKeepCamera =
            cachedBelongs || (!tick.isPlaying && sameGeneration && hasCachedCamera);
        if (m_usesPausedFrame && m_pausedCameraImage) {
            camera = m_pausedCameraImage;
        } else if (canKeepCamera) {
            if (m_cameraGpuFrame && m_cameraGpuFrame->isValid())
                cameraGpu = m_cameraGpuFrame;
            else
                camera = m_cameraFrame;
        }
    }
    const bool hasCamera = camera.has_value() || cameraGpu.has_value();
    if (PreviewCameraFrameContinuityPolicy::shouldHoldPresentedFrame(
            scene, m_renderTick && m_renderTick->cameraIsAvailable, hasCamera))
        return;
    PreviewFrameResources resources;
    if (screen)
        resources.screen = *screen;
    resources.screenGpu = screenGpu;
    resources.screenIsClear = m_suppressScreenContent;
    resources.camera = camera;
    resources.cameraGpu = cameraGpu;
    resources.cameraContentCrop = hasCamera ? m_cameraContentCrop : std::nullopt;
    resources.wallpaper = m_wallpaperFrame;
    resources.wallpaperGpu = m_wallpaperGpuFrame;
    resources.wallpaperIsVideo = scene.background.source.isVideo();
    resources.wallpaperRevision = m_wallpaperRevision;
    // A decoded movie frame is a one-frame resource and the flow background
    // is animated: only time-invariant backgrounds are kept prepared.
    resources.usesPreparedBackground =
        scene.background.source.kind != BackgroundSource::Kind::dynamicFlow &&
        !scene.background.source.isVideo();
    // The independent cursor overlay is already visible above the surface.
    resources.cursor = separatesCursor ? std::nullopt : m_cursorFrame;
    resources.stickers = m_stickerImages;
    static constexpr int kMaxOverlayReaders = 8;
    static constexpr int kMaxOverlayFramesPerSource = 12;
    QSet<QString> activeOverlayPaths;
    for (const auto &vo : plan.scene.videoOverlays) {
        const QString resolved =
            ProjectMediaExchange::resolvePackageMediaPath(m_packagePath, vo.sourcePath);
        activeOverlayPaths.insert(resolved);
        auto entry = m_videoOverlayReaders.value(resolved);
        if (!entry) {
            // Evict least-recently-used reader if pool is at capacity.
            while (m_videoOverlayReaders.size() >= kMaxOverlayReaders) {
                QString victim;
                quint64 oldest = std::numeric_limits<quint64>::max();
                for (auto it = m_videoOverlayReaders.cbegin(); it != m_videoOverlayReaders.cend(); ++it) {
                    if (it.value()->lastUsedTick < oldest) {
                        oldest = it.value()->lastUsedTick;
                        victim = it.key();
                    }
                }
                if (victim.isEmpty())
                    break;
                m_videoOverlayReaders.remove(victim);
            }
            entry = std::make_shared<VideoOverlayCacheEntry>();
            QPointer<SharedPreviewSurface> selfPtr(this);
            std::weak_ptr<VideoOverlayCacheEntry> weakEntry(entry);
            entry->worker = std::thread([weakEntry, resolved, selfPtr] {
                const bool comOwned = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
                struct ComCleanup {
                    bool owned;
                    ~ComCleanup() {
                        if (owned)
                            CoUninitialize();
                    }
                } comCleanup{comOwned};
                std::unique_ptr<VideoReader> reader;
                try {
                    reader = std::make_unique<VideoReader>(resolved);
                    reader->setMaxOutputSize(QSize(1280, 720));
                    reader->setInterruption([weakEntry] {
                        auto locked = weakEntry.lock();
                        if (!locked)
                            return true;
                        std::lock_guard guard(locked->mutex);
                        return locked->stop;
                    });
                } catch (...) {
                    return;
                }
                const double duration = std::max(reader->duration() - 1e-4, 0.0);
                while (true) {
                    double reqTime = 0.0;
                    qint64 reqBucket = -1;
                    {
                        auto locked = weakEntry.lock();
                        if (!locked)
                            return;
                        std::unique_lock ul(locked->mutex);
                        locked->wake.wait(ul, [&] { return locked->stop || locked->hasPending; });
                        if (locked->stop)
                            return;
                        reqTime = std::clamp(locked->pendingTime, 0.0, duration);
                        reqBucket = locked->pendingBucket;
                        locked->hasPending = false;
                    }
                    try {
                        const auto decoded = reader->frameAt(reqTime, 0.03);
                        if (decoded && !decoded->image.isNull()) {
                            if (auto locked = weakEntry.lock()) {
                                std::lock_guard guard(locked->mutex);
                                locked->lastImage = decoded->image;
                                locked->lastTime = reqTime;
                                while (locked->frameBuckets.size() >= kMaxOverlayFramesPerSource) {
                                    qint64 oldestBucket = -1;
                                    quint64 oldestTick = std::numeric_limits<quint64>::max();
                                    for (auto bit = locked->frameBuckets.cbegin();
                                         bit != locked->frameBuckets.cend(); ++bit) {
                                        if (bit.value().usedTick < oldestTick) {
                                            oldestTick = bit.value().usedTick;
                                            oldestBucket = bit.key();
                                        }
                                    }
                                    if (oldestBucket < 0)
                                        break;
                                    locked->frameBuckets.remove(oldestBucket);
                                }
                                locked->frameBuckets.insert(
                                    reqBucket, {decoded->image, ++locked->bucketTick});
                            }
                            if (selfPtr) {
                                QMetaObject::invokeMethod(
                                    selfPtr,
                                    [selfPtr] {
                                        if (!selfPtr)
                                            return;
                                        ++selfPtr->m_contentRevision;
                                        selfPtr->renderCurrentFrame();
                                    },
                                    Qt::QueuedConnection);
                            }
                        }
                    } catch (...) {
                        return;
                    }
                }
            });
            m_videoOverlayReaders.insert(resolved, entry);
        }
        entry->lastUsedTick = ++m_videoOverlayTick;
        const double target = std::max(vo.sourceTime, 0.0);
        const qint64 bucket = qint64(std::llround(target * 30.0));
        QImage overlayImage;
        bool needDecode = false;
        {
            std::lock_guard lock(entry->mutex);
            if (entry->lastImage.isNull() || std::abs(entry->lastTime - target) > 0.015) {
                auto cachedIt = entry->frameBuckets.find(bucket);
                if (cachedIt != entry->frameBuckets.end() && !cachedIt->image.isNull()) {
                    cachedIt->usedTick = ++entry->bucketTick;
                    entry->lastImage = cachedIt->image;
                    entry->lastTime = target;
                } else {
                    entry->pendingTime = target;
                    entry->pendingBucket = bucket;
                    entry->hasPending = true;
                    needDecode = true;
                }
            }
            overlayImage = entry->lastImage;
        }
        if (needDecode)
            entry->wake.notify_one();
        if (!overlayImage.isNull())
            resources.videoOverlays.insert(vo.id, overlayImage);
    }
    // Prune inactive overlay readers when more than 4 readers are resident.
    if (m_videoOverlayReaders.size() > 4) {
        for (auto it = m_videoOverlayReaders.begin(); it != m_videoOverlayReaders.end();) {
            if (!activeOverlayPaths.contains(it.key()))
                it = m_videoOverlayReaders.erase(it);
            else
                ++it;
        }
    }

    if (!m_backend.isReady())
        return;
    setSurfaceVisible(true);
    // PRE-007: the drawable is the selected raster canvas, scaled into view.
    const auto destination = previewDrawablePixelSize(scene.canvasSize);
    m_backend.setDrawablePixelSize(destination);
    const PreviewVisualSignature signature{plan,      separatesCursor, m_contentRevision,
                                           m_backingScale, destination, scene.color};
    if (m_lastSubmittedSignature && *m_lastSubmittedSignature == signature &&
        !(m_usesPausedFrame && m_effectPrewarmPlans != m_lastSubmittedPrewarmPlans))
        return;
    // Inspector sliders can publish dozens of paused 3D frames: only one may
    // wait; playback keeps triple buffering. A full queue only marks dirty
    // and the completion catches up with the newest state.
    const int allowed = PreviewRenderBackpressurePolicy::maximumInFlight(
        m_usesPausedFrame, maximumRenderInFlightCount);
    if (m_renderInFlightCount >= allowed) {
        m_renderDirty = true;
        m_renderDirtyPresentationHostTime = presentationHostTime;
        return;
    }
    ++m_renderInFlightCount;
    m_lastSubmittedSignature = signature;
    m_lastSubmittedPrewarmPlans = m_effectPrewarmPlans;
    ++m_renderGeneration;
    auto job = std::make_shared<PreviewRenderJob>();
    job->generation = m_renderGeneration;
    job->presentationEpochID = m_presentationEpochID;
    job->presentationHostTime = presentationHostTime;
    job->plan = plan;
    if (m_usesPausedFrame)
        job->effectPrewarmPlans = m_effectPrewarmPlans;
    job->resources = std::move(resources);
    job->canvasSize = scene.canvasSize;
    job->destinationPixelSize = destination;
    job->colorContract = scene.color;
    job->isPausedFrame = m_usesPausedFrame;
    job->includesCamera = !m_suppressCameraContent;
    job->includesScreen = !m_suppressScreenContent;
    m_backend.submit(std::move(job));
}

void SharedPreviewSurface::finishRenderSubmission(const PreviewRenderJob &, bool submitted) {
    m_renderInFlightCount = std::max(m_renderInFlightCount - 1, 0);
    if (!submitted) {
        // A failed submission must be eligible for retry.
        m_lastSubmittedSignature.reset();
        m_renderDirty = true;
    }
    // A slot means "submitted to the GPU", not "presented": tying it to
    // presentation capped the producer near 45 fps.
    if (m_renderDirty) {
        m_renderDirty = false;
        const auto host = m_renderDirtyPresentationHostTime;
        m_renderDirtyPresentationHostTime.reset();
        renderCurrentFrame(host);
    }
}

void SharedPreviewSurface::finishRenderCompletion(const PreviewRenderJob &job, bool presented) {
    if (presented && !m_isSuspended && m_isAwaitingResumedFrame &&
        m_presentationEpochID == job.presentationEpochID) {
        // The resumed drawable is ready; the cover may fade away.
        m_isAwaitingResumedFrame = false;
        requestSleepCover(false);
    }
    if (presented && m_renderGeneration == job.generation) {
        if (job.includesCamera)
            emit cameraContentApplied();
        if (job.includesScreen)
            emit screenContentApplied();
        m_lastAppliedIncludesCamera = job.includesCamera;
        m_lastAppliedIncludesScreen = job.includesScreen;
    }
}

void SharedPreviewSurface::windowStateChanged(const WindowState &state, bool explicitForeground) {
    const bool attached = state.hasWindow != m_window.hasWindow;
    m_window = state;
    if (explicitForeground && m_isSuspended && !PreviewPresentationVisibilityPolicy::shouldSuspend(
                                                   state.hasWindow, state.isMinimized,
                                                   state.isVisible, state.isApplicationActive)) {
        resumePresentation();
        return;
    }
    updatePresentationVisibility(attached);
}

void SharedPreviewSurface::updatePlaybackState() {
    m_backend.startDisplayLink(!m_isSuspended && m_playbackController &&
                               m_playbackController->isPlaying());
}

void SharedPreviewSurface::updatePresentationVisibility(bool force) {
    const bool shouldSuspend = PreviewPresentationVisibilityPolicy::shouldSuspend(
        m_window.hasWindow, m_window.isMinimized, m_window.isVisible,
        m_window.isApplicationActive);
    if (!force && shouldSuspend == m_isSuspended) {
        updatePlaybackState();
        return;
    }
    m_isSuspended = shouldSuspend;
    if (shouldSuspend) {
        const quint64 revision = ++m_transitionRevision;
        m_retirementWatchdog.stop();
        m_isAwaitingResumedFrame = false;
        m_hasRetiredForSuspension = false;
        m_backend.startDisplayLink(false);
        ++m_renderGeneration;
        ++m_presentationEpochID;
        m_renderDirty = false;
        m_lastSubmittedSignature.reset();
        // Freeze the last valid pixels while the cover fades in.
        requestSleepCover(true);
        const bool canShowTransition = m_window.isVisible && !m_window.isMinimized;
        if (!canShowTransition || !m_handlesSleepCover) {
            finishSuspension(revision);
        } else {
            // A hidden UI animation may never report completion: bound how
            // long resources stay resident.
            m_retirementWatchdog.disconnect();
            connect(&m_retirementWatchdog, &QTimer::timeout, this,
                    [this, revision] { finishSuspension(revision); });
            m_retirementWatchdog.start(1000);
        }
        return;
    }
    resumePresentation();
}

void SharedPreviewSurface::resumePresentation() {
    ++m_transitionRevision;
    m_retirementWatchdog.stop();
    m_isSuspended = false;
    m_isAwaitingResumedFrame = true;
    installPreviewSurfaceIfNeeded();
    updatePlaybackState();
    m_lastSubmittedSignature.reset();
    renderCurrentFrame();
}

void SharedPreviewSurface::requestSleepCover(bool covered) {
    const quint64 revision = m_transitionRevision;
    // Keep cover changes out of the current UI update; reject stale ones.
    QTimer::singleShot(0, this, [this, revision, covered] {
        if (m_transitionRevision != revision)
            return;
        if (m_handlesSleepCover)
            emit sleepCoverRequested(covered);
        else if (covered)
            finishSuspension(revision);
    });
}

void SharedPreviewSurface::sleepCoverTransitionFinished(bool covered) {
    if (covered)
        finishSuspension(m_transitionRevision);
}

void SharedPreviewSurface::finishSuspension(quint64 revision) {
    if (!m_isSuspended || revision != m_transitionRevision || m_hasRetiredForSuspension)
        return;
    m_hasRetiredForSuspension = true;
    m_retirementWatchdog.stop();
    suspendPreviewSurface();
}

void SharedPreviewSurface::suspendPreviewSurface() {
    const quint64 generation = ++m_retirementGeneration;
    m_backend.updateCursorOverlay({});
    setSurfaceVisible(false);
    // The tiny transparent frame is queued behind every submitted frame.
    m_backend.retire(generation);
}

void SharedPreviewSurface::finishRetirement(quint64 generation) {
    if (PreviewLayerRetirementPolicy::shouldFinalize(generation, m_retirementGeneration,
                                                     m_isSuspended, true))
        m_isRetired = true;
}

void SharedPreviewSurface::installPreviewSurfaceIfNeeded() {
    // Cancel an in-flight retirement before it can release what the returning
    // window is about to reuse, and rebuild whatever it already released.
    ++m_retirementGeneration;
    m_isRetired = false;
    m_backend.reinstall();
}
} // namespace dogsc
