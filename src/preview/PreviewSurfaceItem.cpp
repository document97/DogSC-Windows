#include "PreviewSurfaceItem.h"
#include "core/CameraLetterbox.h"
#include "platform/windows/WindowsFaceRegionTracker.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGTransformNode>
#include <QScreen>
#include <QScopeGuard>
#include <rhi/qrhi.h>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winrt/base.h>
#endif
namespace dogsc {
namespace {
QMatrix4x4 matrix(const QTransform &t) {
    return QMatrix4x4(t);
}
// RES-001: the first published job after resumption; a stale size would
// otherwise fill only part of a resized drawable.
bool sizeMatches(QRhiTexture *texture, QSize expected) {
    return texture && texture->pixelSize() == expected;
}
} // namespace

PreviewCursorOverlayItem::PreviewCursorOverlayItem(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    setAcceptedMouseButtons(Qt::NoButton);
}

void PreviewCursorOverlayItem::setOverlay(const PreviewCursorOverlay &overlay) {
    const auto key = [](const PreviewOverlayLayer &layer) {
        return std::tuple(layer.visible, layer.image.cacheKey(), layer.transform, layer.bounds);
    };
    const auto all = [&](const PreviewCursorOverlay &value) {
        return std::tuple(key(value.gradient), key(value.secondary), key(value.accent),
                          key(value.primary), key(value.image));
    };
    if (all(m_overlay) == all(overlay))
        return;
    m_overlay = overlay;
    m_dirty = true;
    update();
}

QSGNode *PreviewCursorOverlayItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    // One transform + image node per layer, in z order (997...1001).
    auto *root = old ? old : new QSGNode;
    if (!m_dirty && old)
        return root;
    m_dirty = false;
    const PreviewOverlayLayer *layers[] = {&m_overlay.gradient, &m_overlay.secondary,
                                           &m_overlay.accent, &m_overlay.primary,
                                           &m_overlay.image};
    while (root->childCount() < 5) {
        auto *transform = new QSGTransformNode;
        auto *image = window()->createImageNode();
        image->setOwnsTexture(true);
        image->setFiltering(QSGTexture::Linear);
        // Batching compares materials, which requires a texture even while
        // the layer is hidden.
        QImage empty(1, 1, QImage::Format_ARGB32_Premultiplied);
        empty.fill(Qt::transparent);
        image->setTexture(window()->createTextureFromImage(empty));
        transform->appendChildNode(image);
        transform->setFlag(QSGNode::OwnedByParent);
        root->appendChildNode(transform);
    }
    auto *child = root->firstChild();
    for (int index = 0; index < 5; ++index) {
        const auto *layer = layers[index];
        auto *transform = static_cast<QSGTransformNode *>(child);
        auto *image = static_cast<QSGImageNode *>(transform->firstChild());
        if (!layer->visible || layer->image.isNull()) {
            image->setRect(QRectF());
        } else {
            const auto cacheKey = layer->image.cacheKey();
            if (!image->texture() || m_textureKeys[index] != cacheKey) {
                image->setTexture(window()->createTextureFromImage(layer->image));
                m_textureKeys[index] = cacheKey;
            }
            image->setRect(layer->bounds);
            transform->setMatrix(matrix(layer->transform));
        }
        transform->markDirty(QSGNode::DirtyMatrix);
        image->markDirty(QSGNode::DirtyGeometry | QSGNode::DirtyMaterial);
        child = child->nextSibling();
    }
    return root;
}

void PreviewSurfaceChannel::post(std::function<void(SharedPreviewSurface &)> work) {
    std::lock_guard lock(mutex);
    if (!receiver)
        return;
    // The receiver is destroyed only after the item closes this channel
    // under the same lock, so it is alive while the call is queued.
    QMetaObject::invokeMethod(
        receiver,
        [channel = this, work = std::move(work)] {
            SharedPreviewSurface *surface;
            {
                std::lock_guard lock(channel->mutex);
                surface = channel->surface;
            }
            if (surface)
                work(*surface);
        },
        Qt::QueuedConnection);
}

// Composites each job with the shared renderer on Qt Quick's Direct3D 11
// device, between beginExternal/endExternal.
class PreviewSurfaceRenderer final : public QQuickRhiItemRenderer {
  public:
    explicit PreviewSurfaceRenderer(std::shared_ptr<PreviewSurfaceChannel> channel)
        : m_channel(std::move(channel)) {}
    ~PreviewSurfaceRenderer() override {
        releaseGpu();
    }

  protected:
    void initialize(QRhiCommandBuffer *) override {
        if (rhi()->backend() != QRhi::D3D11)
            return;
        const auto *handles = static_cast<const QRhiD3D11NativeHandles *>(rhi()->nativeHandles());
        auto *current = handles ? static_cast<ID3D11Device *>(handles->dev) : nullptr;
        if (current != m_device) {
            // GPU driver reset / hybrid switch: release stale textures tied to the old device.
            releaseGpu();
            m_device = current;
        }
    }

    void synchronize(QQuickRhiItem *rhiItem) override {
        auto *item = static_cast<PreviewSurfaceItem *>(rhiItem);
        item->m_deviceIsD3D11 = rhi()->backend() == QRhi::D3D11;
        m_jobs += item->m_pendingJobs;
        item->m_pendingJobs.clear();
        m_hidden = item->m_hidden;
        if (item->m_pendingRetirement) {
            m_retirement = item->m_pendingRetirement;
            item->m_pendingRetirement.reset();
        }
        // Resumption rebuilds the released device objects lazily.
        m_clearCaches = m_clearCaches || item->m_pendingClearCaches;
        item->m_pendingClearCaches = item->m_pendingReinstall = false;
        m_latestGeneration = item->m_surface->renderGeneration();
        m_latestEpoch = item->m_surface->presentationEpochID();
        m_presented = &item->m_presentedFrames;
    }

    void render(QRhiCommandBuffer *cb) override {
        auto jobs = std::move(m_jobs);
        m_jobs.clear();
        const auto report = [this](const std::shared_ptr<const PreviewRenderJob> &job,
                                   bool submitted, bool presented) {
            m_channel->post([job, submitted, presented](SharedPreviewSurface &surface) {
                surface.finishRenderSubmission(*job, submitted);
                surface.finishRenderCompletion(*job, presented);
            });
        };
        if (m_clearCaches || m_retirement) {
            // Retirement presents a transparent frame behind all submitted
            // work, then releases the textures; resumption rebuilds lazily.
            for (const auto &job : jobs)
                report(job, true, false);
            jobs.clear();
            releaseGpu();
            m_clearCaches = false;
            clearTarget(cb);
            if (m_retirement) {
                const quint64 generation = *m_retirement;
                m_retirement.reset();
                m_channel->post([generation](SharedPreviewSurface &surface) {
                    surface.finishRetirement(generation);
                });
            }
            return;
        }
        if (m_hidden || !m_device) {
            for (const auto &job : jobs)
                report(job, !m_device ? false : true, false);
            clearTarget(cb);
            return;
        }
        // Only one picture reaches the display per frame. Older playback
        // frames of this epoch were submitted; stale paused ones are dropped.
        std::shared_ptr<const PreviewRenderJob> chosen;
        for (const auto &job : jobs) {
            if (chosen)
                report(chosen, true, false);
            chosen = job;
        }
        // A redraw without a job keeps the last picture in the colour buffer.
        if (!chosen)
            return;
        if (PreviewRenderBackpressurePolicy::shouldDiscardBeforeRendering(
                chosen->isPausedFrame, chosen->generation, m_latestGeneration)) {
            report(chosen, true, false);
            return;
        }
        // A job for an old drawable size must not fill part of the new one.
        if (!sizeMatches(colorTexture(), chosen->destinationPixelSize)) {
            report(chosen, false, false);
            return;
        }
        // A retired playback interval finishes its work but never presents
        // over the first frame of the new pause/seek/media epoch.
        if (!PreviewRenderBackpressurePolicy::shouldPresent(chosen->presentationEpochID,
                                                            m_latestEpoch)) {
            report(chosen, true, false);
            return;
        }
        const bool ok = renderJob(cb, *chosen);
        report(chosen, ok, ok);
        if (ok && m_presented)
            ++*m_presented;
    }

  private:
    std::shared_ptr<PreviewSurfaceChannel> m_channel;
    ID3D11Device *m_device = nullptr;
    std::unique_ptr<D3D11ImagePipeline> m_gpu;
    std::unique_ptr<SharedFrameRenderer> m_renderer;
    QVector<std::shared_ptr<const PreviewRenderJob>> m_jobs;
    bool m_hidden = true, m_clearCaches = false;
    std::optional<quint64> m_retirement;
    quint64 m_latestGeneration = 0, m_latestEpoch = 0;
    std::atomic<quint64> *m_presented = nullptr;
    // Persistent textures across frames.
    struct Cached {
        qint64 key = 0;
        GpuImage image;
    };
    QHash<QString, Cached> m_stickers;
    std::optional<Cached> m_wallpaper, m_cursor;
    struct PreparedBackground {
        FrameBackgroundScene scene;
        QSize canvas;
        quint64 wallpaperRevision = 0;
        GpuImage image;
    };
    std::optional<PreparedBackground> m_prepared;
    QVector<PreviewEffectPrewarmSignature> m_preparedEffects;
    std::unique_ptr<WindowsFaceRegionTracker> m_faceTracker;
    double m_lastBeautyReadbackTime = -1e9;

    void releaseGpu() {
        m_stickers.clear();
        m_wallpaper.reset();
        m_cursor.reset();
        m_prepared.reset();
        m_preparedEffects.clear();
        if (m_faceTracker)
            m_faceTracker->reset();
        m_lastBeautyReadbackTime = -1e9;
        m_renderer.reset();
        m_gpu.reset();
    }

    void clearTarget(QRhiCommandBuffer *cb) {
        cb->beginPass(renderTarget(), Qt::transparent, {1.0f, 0});
        cb->endPass();
    }

    GpuImage persistent(std::optional<Cached> &slot, const QImage &image) {
        if (!slot || slot->key != image.cacheKey())
            slot = Cached{image.cacheKey(), m_gpu->upload(image)};
        return slot->image;
    }

    SharedFrameRenderResources upload(const PreviewRenderJob &job) {
        const auto &in = job.resources;
        const auto &sceneForBeauty = job.plan.scene;
        SharedFrameRenderResources resources;
        resources.allowBlockingHtmlRender = job.isPausedFrame;
        if (in.screenIsClear) {
            const QSize clearSize = (in.screenGpu && in.screenGpu->isValid()) ? in.screenGpu->size
                                                                              : in.screen.size();
            resources.screen = m_gpu->transparentFrame(clearSize);
        } else if (in.screenGpu && in.screenGpu->isValid()) {
            resources.screen = m_gpu->importSharedFrame(*in.screenGpu);
            if (!resources.screen.isValid() && !in.screen.isNull())
                resources.screen = m_gpu->uploadFrame(in.screen);
        } else {
            resources.screen = m_gpu->uploadFrame(in.screen);
        }
        const auto feedBeautyTracker = [&](const std::optional<QImage> &cpuImg,
                                           const GpuImage &gpuImg) {
            if (!m_faceTracker)
                m_faceTracker = std::make_unique<WindowsFaceRegionTracker>();
            if (cpuImg && !cpuImg->isNull()) {
                m_faceTracker->submitFrame(*cpuImg, sceneForBeauty.time);
            } else if (gpuImg.isValid() &&
                       std::abs(sceneForBeauty.time - m_lastBeautyReadbackTime) >= 1.0 / 12.0) {
                m_lastBeautyReadbackTime = sceneForBeauty.time;
                const QSize sz = gpuImg.size;
                const double scale =
                    std::min(1.0, 320.0 / double(std::max({sz.width(), sz.height(), 1})));
                const QSize thumbSize(std::max(16, int(std::lround(sz.width() * scale))),
                                      std::max(16, int(std::lround(sz.height() * scale))));
                const GpuImage thumb = m_gpu->resample(gpuImg, thumbSize, gpuImg.area());
                m_faceTracker->submitFrame(m_gpu->readback(thumb), sceneForBeauty.time);
            }
            resources.cameraFaceRegions = m_faceTracker->regionsAt(sceneForBeauty.time);
        };
        GpuImage cameraGpuImg;
        if (in.cameraGpu && in.cameraGpu->isValid())
            cameraGpuImg = m_gpu->importSharedFrame(*in.cameraGpu);
        if (!cameraGpuImg.isValid() && in.camera && !in.camera->isNull())
            cameraGpuImg = m_gpu->uploadFrame(*in.camera);
        if (cameraGpuImg.isValid()) {
            resources.camera = cameraGpuImg;
            resources.cameraContentCrop = in.cameraContentCrop;
            if (sceneForBeauty.camera && sceneForBeauty.camera->beauty.isEnabled())
                feedBeautyTracker(in.camera, cameraGpuImg);
        } else if (sceneForBeauty.screen.beauty.isEnabled() && !in.screenIsClear &&
                   resources.screen.isValid()) {
            const std::optional<QImage> screenCpu =
                in.screen.isNull() ? std::nullopt : std::optional<QImage>(in.screen);
            feedBeautyTracker(screenCpu, resources.screen);
        }
        if (!in.usesPreparedBackground) {
            m_wallpaper.reset();
            if (in.wallpaperGpu && in.wallpaperGpu->isValid()) {
                const GpuImage wp = m_gpu->importSharedFrame(*in.wallpaperGpu);
                if (wp.isValid())
                    resources.wallpaper = wp;
            }
            if (!resources.wallpaper && in.wallpaper && !in.wallpaper->isNull())
                resources.wallpaper = m_gpu->uploadFrame(*in.wallpaper);
        } else if (in.wallpaper && !in.wallpaper->isNull()) {
            if (!m_wallpaper || m_wallpaper->key != qint64(in.wallpaperRevision))
                m_wallpaper = Cached{qint64(in.wallpaperRevision), m_gpu->upload(*in.wallpaper)};
            resources.wallpaper = m_wallpaper->image;
        } else {
            m_wallpaper.reset();
        }
        if (in.cursor)
            resources.cursor = persistent(m_cursor, *in.cursor);
        QSet<QString> used;
        for (auto it = in.stickers.cbegin(); it != in.stickers.cend(); ++it) {
            auto &slot = m_stickers[it.key()];
            if (!slot.image.isValid() || slot.key != it->cacheKey())
                slot = Cached{it->cacheKey(), m_gpu->upload(*it)};
            resources.stickers.insert(it.key(), slot.image);
            used.insert(it.key());
        }
        for (auto it = m_stickers.begin(); it != m_stickers.end();)
            it = used.contains(it.key()) ? std::next(it) : m_stickers.erase(it);
        for (auto it = in.videoOverlays.cbegin(); it != in.videoOverlays.cend(); ++it) {
            if (!it->isNull())
                resources.videoOverlays.insert(it.key(), m_gpu->uploadFrame(*it));
        }
        // Keep the time-invariant background as one stable texture: the same
        // transform/blur graph is not lowered again on every tick.
        const auto &scene = job.plan.scene;
        if (in.usesPreparedBackground) {
            const QSize canvas = SharedFrameRenderer::canvasPixels(scene.canvasSize);
            if (!m_prepared || !(m_prepared->scene == scene.background) ||
                m_prepared->canvas != canvas ||
                m_prepared->wallpaperRevision != in.wallpaperRevision) {
                const auto lowered = m_renderer->backgroundImage(
                    scene.background, canvas,
                    resources.wallpaper ? &*resources.wallpaper : nullptr, scene.time);
                m_prepared = PreparedBackground{scene.background, canvas, in.wallpaperRevision,
                                                m_gpu->persistentCopy(lowered)};
            }
            resources.preparedBackground = m_prepared->image;
        } else {
            m_prepared.reset();
        }
        return resources;
    }

    bool renderJob(QRhiCommandBuffer *cb, const PreviewRenderJob &job) {
        auto *target = colorTexture();
        if (!target)
            return false;
        cb->beginExternal();
        const auto endExternal = qScopeGuard([&] { cb->endExternal(); });
        bool ok = false;
        try {
            if (!m_gpu) {
                m_gpu = std::make_unique<D3D11ImagePipeline>(m_device);
                m_renderer = std::make_unique<SharedFrameRenderer>(*m_gpu);
            }
            m_gpu->beginFrame();
            const auto resources = upload(job);
            const auto rendered = SharedPreviewFramePipeline::render(*m_renderer, job.plan,
                                                                     resources);
            const auto destination = SharedPreviewFramePipeline::destinationImage(
                *m_gpu, rendered, job.canvasSize, job.destinationPixelSize);
            m_gpu->present(destination,
                           reinterpret_cast<ID3D11Texture2D *>(target->nativeTexture().object));
            // This is preparation, not another visible render: one upcoming
            // combined effect graph warms masks, text and pooled surfaces.
            if (job.isPausedFrame)
                for (const auto &plan : job.effectPrewarmPlans) {
                    const PreviewEffectPrewarmSignature signature(plan, resources,
                                                                  job.destinationPixelSize);
                    if (m_preparedEffects.contains(signature))
                        continue;
                    if (m_preparedEffects.size() >= 16)
                        m_preparedEffects.clear();
                    SharedPreviewFramePipeline::render(*m_renderer, plan, resources);
                    m_preparedEffects.push_back(signature);
                    break; // one graph per idle frame
                }
            ok = true;
#ifdef Q_OS_WIN
        } catch (const winrt::hresult_error &) {
            ok = false;
#endif
        } catch (const std::exception &) {
            ok = false;
        } catch (...) {
            ok = false;
        }
        return ok;
    }
};

PreviewSurfaceItem::PreviewSurfaceItem(QQuickItem *parent)
    : QQuickRhiItem(parent), m_channel(std::make_shared<PreviewSurfaceChannel>()) {
    m_surface = std::make_unique<SharedPreviewSurface>(*this);
    m_channel->receiver = &m_receiver;
    m_channel->surface = m_surface.get();
    m_overlay = new PreviewCursorOverlayItem(this);
    m_overlay->setZ(1);
    // The preview is passive: the editor's overlays own every hit target.
    setAcceptedMouseButtons(Qt::NoButton);
    setAlphaBlending(true);
    if (qgetenv("QSG_RHI_HDR").compare("scrgb", Qt::CaseInsensitive) == 0)
        setColorBufferFormat(QQuickRhiItem::TextureFormat::RGBA16F);
    setFlag(ItemHasContents);
    m_throttleTimer.setSingleShot(true);
    m_throttleTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_throttleTimer, &QTimer::timeout, this, [this] {
        if (m_displayLinkRunning && window())
            window()->update();
    });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                publishWindowState(state == Qt::ApplicationActive);
            });
    // A parent passed to the constructor sets the window before this class
    // can observe the scene change.
    attachWindow(window());
}

PreviewSurfaceItem::~PreviewSurfaceItem() {
    m_throttleTimer.stop();
    {
        std::lock_guard lock(m_channel->mutex);
        m_channel->receiver = nullptr;
        m_channel->surface = nullptr;
    }
    m_surface->invalidate();
}

QQuickRhiItemRenderer *PreviewSurfaceItem::createRenderer() {
    return new PreviewSurfaceRenderer(m_channel);
}

void PreviewSurfaceItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickRhiItem::geometryChange(newGeometry, oldGeometry);
    m_overlay->setSize(newGeometry.size());
    if (newGeometry.size() != oldGeometry.size())
        m_surface->setViewGeometry(newGeometry.size(), window() ? window()->devicePixelRatio() : 1);
}

void PreviewSurfaceItem::itemChange(ItemChange change, const ItemChangeData &value) {
    QQuickRhiItem::itemChange(change, value);
    if (change == ItemDevicePixelRatioHasChanged)
        m_surface->setViewGeometry(size(), value.realValue);
    else if (change == ItemSceneChange)
        attachWindow(value.window);
}

void PreviewSurfaceItem::releaseResources() {
    QQuickRhiItem::releaseResources();
}

void PreviewSurfaceItem::attachWindow(QQuickWindow *window) {
    disconnect(m_animatingConnection);
    disconnect(m_visibilityConnection);
    disconnect(m_stateConnection);
    if (window) {
        m_animatingConnection = connect(window, &QQuickWindow::afterAnimating, this,
                                        &PreviewSurfaceItem::displayLinkFired);
        m_visibilityConnection = connect(window, &QWindow::visibilityChanged, this,
                                         [this] { publishWindowState(); });
        m_stateConnection = connect(window, &QWindow::windowStateChanged, this,
                                    [this](Qt::WindowState state) {
                                        publishWindowState(state != Qt::WindowMinimized);
                                    });
        m_surface->setViewGeometry(size(), window->devicePixelRatio());
    }
    publishWindowState();
}

void PreviewSurfaceItem::publishWindowState(bool explicitForeground) {
    auto *w = window();
    SharedPreviewSurface::WindowState state;
    state.hasWindow = w != nullptr;
    state.isMinimized = w && (w->windowStates() & Qt::WindowMinimized);
    state.isVisible = w && w->isVisible() && w->visibility() != QWindow::Hidden &&
                      w->visibility() != QWindow::Minimized;
    state.isApplicationActive = !m_suspendsWhenInactive ||
                                qGuiApp->applicationState() == Qt::ApplicationActive;
    m_surface->windowStateChanged(state, explicitForeground);
}

void PreviewSurfaceItem::displayLinkFired() {
    if (!m_displayLinkRunning)
        return;
    // Present at most 60 Hz on high-refresh displays (120/144 Hz), while letting
    // native 60 Hz displays ride VSync directly without timer jitter halving FPS to 30.
    constexpr double budget = 1.0 / PreviewAnimationCadence::framesPerSecond;
    const double refresh =
        window() && window()->screen() ? std::max(window()->screen()->refreshRate(), 1.0) : 60.0;
    if (refresh > 65.0 && m_lastTick.isValid()) {
        const double elapsed = m_lastTick.nsecsElapsed() / 1e9;
        if (elapsed < budget - 0.004) {
            const int remainingMs = std::max(1, int((budget - elapsed) * 1000.0));
            if (!m_throttleTimer.isActive())
                m_throttleTimer.start(remainingMs);
            return;
        }
    }
    m_throttleTimer.stop();
    m_lastTick.restart();
    m_surface->displayLinkDidFire(editorPlaybackUptime() + 1.0 / refresh);
    if (m_displayLinkRunning && window())
        window()->update();
}

void PreviewSurfaceItem::setSuspendsWhenApplicationInactive(bool suspends) {
    m_suspendsWhenInactive = suspends;
    publishWindowState();
}

void PreviewSurfaceItem::refreshWindowState(bool explicitForeground) {
    publishWindowState(explicitForeground);
}

bool PreviewSurfaceItem::isReady() const {
    return m_deviceIsD3D11.load();
}

void PreviewSurfaceItem::setSurfaceVisible(bool visible) {
    m_hidden = !visible;
    update();
}

void PreviewSurfaceItem::setDrawablePixelSize(QSize size) {
    if (fixedColorBufferWidth() != size.width())
        setFixedColorBufferWidth(size.width());
    if (fixedColorBufferHeight() != size.height())
        setFixedColorBufferHeight(size.height());
}

void PreviewSurfaceItem::submit(std::shared_ptr<const PreviewRenderJob> job) {
    m_pendingJobs.push_back(std::move(job));
    update();
}

void PreviewSurfaceItem::updateCursorOverlay(const PreviewCursorOverlay &overlay) {
    m_overlay->setOverlay(overlay);
}

void PreviewSurfaceItem::retire(quint64 generation) {
    m_pendingRetirement = generation;
    // The released drawable shrinks to 2x2 like the retired CAMetalLayer.
    setFixedColorBufferWidth(2);
    setFixedColorBufferHeight(2);
    update();
}

void PreviewSurfaceItem::reinstall() {
    m_pendingReinstall = true;
    update();
}

void PreviewSurfaceItem::clearCaches() {
    m_pendingClearCaches = true;
    update();
}

void PreviewSurfaceItem::startDisplayLink(bool running) {
    if (m_displayLinkRunning == running)
        return;
    m_displayLinkRunning = running;
    m_throttleTimer.stop();
    m_lastTick.invalidate();
    if (running && window())
        window()->update();
}
} // namespace dogsc
