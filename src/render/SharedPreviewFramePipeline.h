// DogSCApp/SharedPreviewFramePipeline.swift and SharedPreviewEffectPreparation
// .swift: the preview-only media boundary and the policies that decide when a
// preview frame is submitted, presented or held. Timeline interpretation stays
// in the frame-scene evaluator; this only carries frames into the compositor
// export also uses. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "SharedFrameRenderer.h"
#include <list>
namespace dogsc {
struct PreviewVisualSignature {
    FrameRenderPlan plan;
    bool separatesCursor = false;
    quint64 contentRevision = 0;
    double backingScale = 1;
    QSize destinationPixelSize;
    FrameColorContract colorContract;
    // Presentation/output time and scene.time are evaluation provenance,
    // except for dynamic backgrounds whose phase is drawn from scene.time.
    bool operator==(const PreviewVisualSignature &) const;
};

// The cursor overlay's appearance changes far less often than its position.
struct PreviewCursorOverlayAppearance {
    QString assetId;
    std::optional<FrameShadow> shadow;
    HexColor clickColor;
    CursorClickEffectStyle clickStyle = CursorClickEffectStyle::ripple;
    double clickOpacity = 0, clickScale = 1, clickDiameter = 0, clickLineWidth = 0;
    explicit PreviewCursorOverlayAppearance(const FrameCursorScene &);
    bool operator==(const PreviewCursorOverlayAppearance &) const = default;
};
// Rasterized cursor contents: the on-screen pixel size changes on zoom or
// resize, the pointer position every display tick.
struct PreviewCursorContentsSignature {
    QString assetId;
    int width = 1, height = 1;
    bool operator==(const PreviewCursorContentsSignature &) const = default;
    // Basis arithmetic can turn 110 into 110.00000000000003; never allocate
    // another bitmap for that roundoff.
    static int pixelDimension(double value);
};
// A few recent cursor shapes/sizes; tiny bitmaps only.
class PreviewCursorBitmapCache {
  public:
    QImage image(const PreviewCursorContentsSignature &, const std::function<QImage()> &make);
    void reset();
    qsizetype count() const {
        return qsizetype(m_entries.size());
    }

  private:
    struct Entry {
        PreviewCursorContentsSignature signature;
        QImage image;
        qint64 cost() const {
            return image.sizeInBytes();
        }
    };
    std::list<Entry> m_entries; // least recent first
    qint64 m_totalCost = 0;
    static constexpr qint64 costLimit = 2 * 1024 * 1024;
    static constexpr int countLimit = 12;
};

struct PreviewPresentationEpoch {
    std::optional<quint64> mediaGeneration, discontinuityID;
    bool isPlaying = false;
    bool operator==(const PreviewPresentationEpoch &) const = default;
};

// At an auxiliary-camera gap the camera must seek before its first resumed
// pixel; a fullscreen camera scene must never reveal the screen meanwhile.
namespace PreviewCameraFrameContinuityPolicy {
bool canUseCachedFrame(std::optional<quint64> cachedMediaGeneration,
                       std::optional<quint64> cachedDiscontinuityID,
                       quint64 currentMediaGeneration, quint64 currentDiscontinuityID,
                       bool presentationIsPaused);
// A bubble disappearing is as visible as a fullscreen flash: hold the whole
// presented frame until both required layers are ready.
bool shouldHoldPresentedFrame(const FrameScene &, bool cameraIsExpected, bool hasCameraFrame);
} // namespace PreviewCameraFrameContinuityPolicy
namespace PreviewPresentationVisibilityPolicy {
bool shouldSuspend(bool hasWindow, bool isMinimized, bool isVisible,
                   bool isApplicationActive = true);
}
namespace PreviewLayerRetirementPolicy {
// A retirement may dismantle the surface only if the window has not resumed
// or started a newer retirement while the GPU command was in flight.
bool shouldFinalize(quint64 requestedGeneration, quint64 latestGeneration, bool isSuspended,
                    bool ownsRequestedLayer);
}
namespace PreviewRenderBackpressurePolicy {
int maximumInFlight(bool isPausedFrame, int playbackLimit);
// A queued paused frame has no value once a newer one exists. Playback frames
// are never dropped by generation (that was the ~45 fps cadence bug).
bool shouldDiscardBeforeRendering(bool isPausedFrame, quint64 generation,
                                  quint64 latestGeneration);
// A pause, seek or media swap changes the epoch; an old playback frame must
// never present over the new interval.
bool shouldPresent(quint64 jobEpochID, quint64 latestEpochID);
} // namespace PreviewRenderBackpressurePolicy

// Branches, output size and resource availability identify an effect graph;
// animated coordinates do not.
struct PreviewEffectPrewarmSignature {
    int width = 0, height = 0;
    QVector<bool> branches;
    QVector<int> mosaicStyles;
    QVector<QVector<bool>> stickerBranches;
    PreviewEffectPrewarmSignature(const FrameRenderPlan &, const SharedFrameRenderResources &,
                                  QSize size);
    bool operator==(const PreviewEffectPrewarmSignature &) const = default;
};

namespace SharedPreviewFramePipeline {
// Whether the cursor can travel in its own cheap overlay above the raster
// surface with an identical visual result.
bool canSeparateCursor(const FrameRenderPlan &);
FrameRenderPlan rasterPlan(const FrameRenderPlan &);
FrameRenderPlan rasterPlan(const FrameRenderPlan &, bool separatesCursor);
// The shared compositor over a canvas-sized extent.
GpuImage render(SharedFrameRenderer &, const FrameRenderPlan &,
                const SharedFrameRenderResources &);
// The canvas ready to be presented into a drawable of `destination` pixels
// (pre-filtered when presentation reduces it).
GpuImage destinationImage(D3D11ImagePipeline &, const GpuImage &rendered, QSizeF canvasSize,
                          QSize destination);
} // namespace SharedPreviewFramePipeline
} // namespace dogsc
