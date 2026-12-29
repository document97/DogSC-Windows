// DogSCApp/SharedRenderedPreviewSurface.swift, SharedPreviewRenderPipeline
// .swift, SharedPreviewLayerRetirement.swift and SharedPreviewWindowVisibility
// .swift: the passive preview surface. The editor UI owns hit targets and
// handles; every visible project pixel below them comes from the shared
// compositor. This class is the main-thread state machine; a render backend
// (the Qt Quick item) owns the GPU. Copyright (c) 2026 神烦老狗. MIT.
#pragma once
#include "PreviewCursorOverlay.h"
#include "editor/PreviewPlaybackEvaluation.h"
#include "platform/windows/PlaybackEngine.h"
#include "platform/windows/PreviewWallpaperVideoPlayback.h"
#include "platform/windows/VideoReader.h"
#include "render/SharedGpuFrame.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <condition_variable>
#include <mutex>
#include <thread>
namespace dogsc {
// CPU/GPU media for one job; the backend imports or uploads them on its render thread.
struct PreviewFrameResources {
    QImage screen;
    std::optional<SharedGpuFrame> screenGpu;
    bool screenIsClear = false; // drag suppression: same geometry, no pixels
    std::optional<QImage> camera;
    std::optional<SharedGpuFrame> cameraGpu;
    std::optional<NormalizedCrop> cameraContentCrop;
    std::optional<QImage> wallpaper;
    std::optional<SharedGpuFrame> wallpaperGpu;
    bool wallpaperIsVideo = false;
    quint64 wallpaperRevision = 0;
    // Time-invariant backgrounds are lowered once and kept on the GPU.
    bool usesPreparedBackground = false;
    std::optional<QImage> cursor;
    QHash<QString, QImage> stickers;
    QHash<QString, QImage> videoOverlays;
};
// The background render-job payload: values only, safe across threads.
struct PreviewRenderJob {
    quint64 generation = 0;
    // Stable across consecutive playback frames; changes for pause, seek and
    // prepared-media replacement.
    quint64 presentationEpochID = 0;
    // The display deadline this playback frame was evaluated for.
    std::optional<double> presentationHostTime;
    FrameRenderPlan plan;
    // Upcoming combined effect plans, prepared only after paused idle.
    QVector<FrameRenderPlan> effectPrewarmPlans;
    PreviewFrameResources resources;
    QSizeF canvasSize;
    // The drawable size: the selected raster canvas, never view x scale.
    QSize destinationPixelSize;
    FrameColorContract colorContract;
    bool isPausedFrame = false;
    // Whether the frame contains real camera/screen content (false during
    // drag suppression), so the editing overlays may hand back.
    bool includesCamera = true, includesScreen = true;
};
// Everything the editor view passes on each update.
struct SharedPreviewInputs {
    std::shared_ptr<EditorPlaybackVideoOutput> screenOutput, cameraOutput;
    std::optional<NormalizedCrop> cameraContentCrop;
    std::optional<EditorPlaybackRenderTick> renderTick;
    bool usesPausedFrame = false;
    FrameRenderPlan renderPlan;
    FrameScene semanticScene;
    QVector<FrameRenderPlan> effectPrewarmPlans;
    std::optional<QImage> pausedScreenImage, pausedCameraImage, wallpaperImage;
    QString wallpaperVideoPath;
    QHash<QString, QImage> stickerImages;
    QString packagePath;
    bool suppressCameraContent = false, suppressScreenContent = false;
};
using SharedPreviewPlaybackFrameProvider =
    std::function<SharedPreviewPlaybackFrame(const EditorPlaybackRenderTick &)>;

// What the surface drives on the render side.
class SharedPreviewRenderBackend {
  public:
    virtual ~SharedPreviewRenderBackend() = default;
    // The GPU device exists (CAMetalLayer.device != nil).
    virtual bool isReady() const = 0;
    virtual void setSurfaceVisible(bool) = 0;
    virtual void setDrawablePixelSize(QSize) = 0;
    // Renders and presents asynchronously, then calls the surface's
    // finishRenderSubmission and finishRenderCompletion on its thread.
    virtual void submit(std::shared_ptr<const PreviewRenderJob>) = 0;
    virtual void updateCursorOverlay(const PreviewCursorOverlay &) = 0;
    // RES-001: present a tiny transparent frame behind all submitted work and
    // release the GPU resources, then call finishRetirement(generation).
    virtual void retire(quint64 generation) = 0;
    // RES-002: rebuild what retirement released.
    virtual void reinstall() = 0;
    // Queue-owned caches are cleared after all enqueued work (invalidate).
    virtual void clearCaches() = 0;
    virtual void startDisplayLink(bool running) = 0;
};

class SharedPreviewSurface : public QObject {
    Q_OBJECT
  public:
    explicit SharedPreviewSurface(SharedPreviewRenderBackend &, QObject *parent = nullptr);
    ~SharedPreviewSurface() override;
    void configurePlayback(EditorPlaybackController *, SharedPreviewPlaybackFrameProvider);
    void update(const SharedPreviewInputs &);
    void invalidate();
    // View geometry in points and the device pixel ratio of its window.
    void setViewGeometry(QSizeF bounds, double backingScale);
    // The display link fired for the frame shown at `targetTimestamp`
    // (editorPlaybackUptime seconds).
    void displayLinkDidFire(double targetTimestamp);
    void renderCurrentFrame(std::optional<double> presentationHostTime = std::nullopt);

    // Window visibility (SharedPreviewWindowVisibilityController).
    struct WindowState {
        bool hasWindow = false, isMinimized = false, isVisible = false,
             isApplicationActive = true;
    };
    void windowStateChanged(const WindowState &, bool explicitForegroundSignal = false);
    bool presentationIsSuspended() const {
        return m_isSuspended;
    }
    // Set when a UI cover handles sleepCoverRequested; otherwise suspension
    // retires immediately.
    void setHandlesSleepCover(bool handles) {
        m_handlesSleepCover = handles;
    }
    void sleepCoverTransitionFinished(bool covered);

    // Backend completions, on this object's thread.
    void finishRenderSubmission(const PreviewRenderJob &, bool submitted);
    void finishRenderCompletion(const PreviewRenderJob &, bool presented);
    void finishRetirement(quint64 generation);

    // Read-only state for the renderer and tests.
    quint64 renderGeneration() const {
        return m_renderGeneration;
    }
    quint64 presentationEpochID() const {
        return m_presentationEpochID;
    }
    quint64 retirementGeneration() const {
        return m_retirementGeneration;
    }
    int renderInFlightCount() const {
        return m_renderInFlightCount;
    }
    bool isRenderDirty() const {
        return m_renderDirty;
    }
    quint64 contentRevision() const {
        return m_contentRevision;
    }
    bool isSurfaceVisible() const {
        return m_surfaceVisible;
    }
    bool isRetired() const {
        return m_isRetired;
    }
    int videoOverlayReaderCount() const {
        return int(m_videoOverlayReaders.size());
    }
    int videoOverlayCachedFrameCount() const;
    void clearOverlayCaches();
    PreviewWallpaperVideoPlayback &wallpaperVideoPlayback() {
        return m_wallpaperVideo;
    }
    static constexpr int maximumRenderInFlightCount = 3;
  signals:
    void cameraContentApplied();
    void screenContentApplied();
    // The UI fades an opaque cover in (true) or out (false) and reports back
    // through sleepCoverTransitionFinished.
    void sleepCoverRequested(bool covered);

  private:
    SharedPreviewRenderBackend &m_backend;
    QPointer<EditorPlaybackController> m_playbackController;
    SharedPreviewPlaybackFrameProvider m_frameProvider;
    std::shared_ptr<EditorPlaybackVideoOutput> m_screenOutput, m_cameraOutput;
    std::optional<NormalizedCrop> m_cameraContentCrop;
    std::optional<EditorPlaybackRenderTick> m_renderTick;
    bool m_usesPausedFrame = false;
    std::optional<FrameRenderPlan> m_renderPlan;
    std::optional<FrameScene> m_semanticScene;
    QVector<FrameRenderPlan> m_effectPrewarmPlans, m_lastSubmittedPrewarmPlans;
    bool m_suppressCameraContent = false, m_suppressScreenContent = false;
    std::optional<bool> m_lastAppliedIncludesCamera, m_lastAppliedIncludesScreen;
    int m_renderInFlightCount = 0;
    bool m_renderDirty = false;
    std::optional<double> m_renderDirtyPresentationHostTime;
    QSizeF m_viewBounds;
    double m_backingScale = 1;
    PreviewCursorOverlayBuilder m_cursorOverlay;

    std::optional<QImage> m_screenFrame, m_cameraFrame;
    std::optional<SharedGpuFrame> m_screenGpuFrame, m_cameraGpuFrame;
    std::optional<double> m_screenFrameTime, m_cameraFrameTime;
    std::optional<quint64> m_cameraFrameMediaGeneration, m_cameraFrameDiscontinuityID;
    std::optional<QImage> m_pausedScreenImage, m_pausedCameraImage, m_wallpaperImage,
        m_wallpaperFrame;
    std::optional<SharedGpuFrame> m_wallpaperGpuFrame;
    QString m_wallpaperVideoPath;
    bool m_wallpaperVideoHasLiveFrame = false;
    PreviewWallpaperVideoPlayback m_wallpaperVideo;
    QHash<QString, QImage> m_stickerImages;
    QString m_packagePath;
    struct VideoOverlayCacheEntry {
        struct CachedFrame {
            QImage image;
            quint64 usedTick = 0;
        };
        std::mutex mutex;
        std::condition_variable wake;
        std::thread worker;
        bool stop = false;
        bool hasPending = false;
        double pendingTime = 0.0;
        qint64 pendingBucket = -1;
        double lastTime = -1.0;
        QImage lastImage;
        quint64 lastUsedTick = 0;
        quint64 bucketTick = 0;
        QHash<qint64, CachedFrame> frameBuckets;
        ~VideoOverlayCacheEntry() {
            {
                std::lock_guard lock(mutex);
                stop = true;
            }
            wake.notify_all();
            if (worker.joinable())
                worker.join();
        }
    };
    QHash<QString, std::shared_ptr<VideoOverlayCacheEntry>> m_videoOverlayReaders;
    quint64 m_videoOverlayTick = 0;
    quint64 m_wallpaperRevision = 0;
    std::optional<QString> m_cursorAssetId;
    std::optional<QImage> m_cursorFrame;
    quint64 m_contentRevision = 0;
    std::optional<PreviewVisualSignature> m_lastSubmittedSignature;
    std::optional<FrameColorContract> m_colorContract;

    quint64 m_renderGeneration = 0;
    PreviewPresentationEpoch m_presentationEpochIdentity;
    quint64 m_presentationEpochID = 0;
    quint64 m_retirementGeneration = 0;
    bool m_surfaceVisible = false;
    bool m_isRetired = false;

    // Window visibility controller state.
    bool m_isSuspended = true;
    bool m_isAwaitingResumedFrame = false;
    quint64 m_transitionRevision = 0;
    bool m_hasRetiredForSuspension = false;
    bool m_handlesSleepCover = false;
    WindowState m_window;
    QTimer m_retirementWatchdog;

    void applyFrameContract(const std::optional<EditorPlaybackRenderTick> &, bool usesPausedFrame,
                            const FrameRenderPlan &, const FrameScene &,
                            const QVector<FrameRenderPlan> &effectPrewarmPlans);
    void setSurfaceVisible(bool);
    void updatePlaybackState();
    void updatePresentationVisibility(bool force);
    void resumePresentation();
    void requestSleepCover(bool covered);
    void finishSuspension(quint64 revision);
    void suspendPreviewSurface();
    void installPreviewSurfaceIfNeeded();
    std::optional<PlaybackVideoFrame> decodedFrame(EditorPlaybackVideoOutput *, double itemTime,
                                                   std::optional<double> &lastTime,
                                                   bool allowCachedFrame);
};
} // namespace dogsc
