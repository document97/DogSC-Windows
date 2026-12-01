// The independent cursor overlay of DogSCApp/SharedRenderedPreviewSurface.swift
// (CUR-002/PRE-002): the synthetic pointer and its click effect as a few small
// layers above the raster surface, so a 60-120 Hz pointer never recomposites
// the full canvas. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "render/SharedPreviewFramePipeline.h"
#include <QImage>
#include <QTransform>
namespace dogsc {
struct PreviewOverlayLayer {
    bool visible = false;
    QImage image;
    // The image covers `bounds` in layer coordinates (canvas units, y down);
    // `transform` maps layer coordinates to view points.
    QRectF bounds;
    QTransform transform;
};
struct PreviewCursorOverlay {
    // Bottom first: glow gradient, secondary ring, accent burst, primary
    // shape, pointer image.
    PreviewOverlayLayer gradient, secondary, accent, primary, image;
    bool anyVisible() const {
        return gradient.visible || secondary.visible || accent.visible || primary.visible ||
               image.visible;
    }
};
// Builds the overlay for one scene. The pointer bitmap is rasterized at its
// exact on-screen pixel size and re-rasterized only when that size changes.
class PreviewCursorOverlayBuilder {
  public:
    // Supplies a cursor style's artwork at an exact pixel size.
    using Rasterizer = std::function<QImage(const QString &assetId, int width, int height)>;
    explicit PreviewCursorOverlayBuilder(Rasterizer = {});
    PreviewCursorOverlay update(const FrameScene &, bool separatesCursor, QSizeF viewBounds,
                                double backingScale);
    void reset();
    const PreviewCursorBitmapCache &bitmapCache() const {
        return m_bitmaps;
    }
    // Maps a canvas rectangle's local patch through the screen projection to
    // view points (lowered to an affine basis at three corners).
    static std::optional<QTransform>
    projectedGeometry(const CompositionRect &rect, const ProjectedScreenPointMapper &projection,
                      double scaleX, double scaleY, double rotationRadians = 0,
                      std::optional<CompositionPoint> rotationAnchor = std::nullopt);

  private:
    Rasterizer m_rasterize;
    std::optional<PreviewCursorOverlayAppearance> m_appearance;
    std::optional<PreviewCursorContentsSignature> m_contentsSignature;
    PreviewCursorBitmapCache m_bitmaps;
    QImage m_pointerImage;
    PreviewOverlayLayer m_imageLayer;
};
} // namespace dogsc
