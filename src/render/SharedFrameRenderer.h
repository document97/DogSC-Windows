// DogSCApp/SharedFrameRenderer.swift, SharedFrameCursorRenderer.swift,
// SharedFrameOverlayRenderer.swift and SharedFrameCompositor.swift lowered to
// Direct3D 11. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ContinuousCornerMask.h"
#include "SharedFrameBackground.h"
#include "core/FrameScene.h"
#include <QHash>
namespace dogsc {
// API-specific media frames consumed by the shared compositor. Project state
// and timeline interpretation deliberately do not cross this boundary; all
// geometry and visual values live in the immutable FrameScene.
struct SharedFrameRenderResources {
    GpuImage screen;
    std::optional<GpuImage> camera, wallpaper, cursor;
    QHash<QString, GpuImage> stickers; // keyed by relative path
    // A caller-owned, already-lowered canvas background kept alive across
    // playback frames (the editor's prepared wallpaper or pattern).
    std::optional<GpuImage> preparedBackground;
    QHash<QString, GpuImage> videoOverlays; // keyed by VideoClip::id
    QVector<CameraBeautyFaceRegion> cameraFaceRegions;
    // Optional letterbox crop applied directly in GPU UV space (avoids CPU QImage::copy).
    std::optional<NormalizedCrop> cameraContentCrop;
    // True for paused preview & export (synchronous exact HTML frames); false during live
    // playback so WebView2 cache misses warm asynchronously instead of stalling the frame.
    bool allowBlockingHtmlRender = true;
};
// The cursor layer as drawable parts plus its footprint, so a screen-attached
// cursor can travel through the same homography as the screen.
struct SharedFrameCursorLayer {
    struct Shape {
        enum class Kind { fill, ring, glow };
        Kind kind = Kind::fill;
        CompositionRect rect;
        double lineWidth = 0;
        QColor color;
    };
    CompositionRect sprite;
    CompositionPoint pointer;
    double rotationRadians = 0;
    QVector<Shape> clicks; // drawing order, bottom first
    CompositionRect footprint;
};
// The single lowering of a backend-neutral FrameScene. A screen-attached
// cursor is drawn with the screen before projection, so preview and export
// share one perspective implementation; the camera stays an independent top
// layer. An axis-aligned quad takes the 2D path.
class SharedFrameRenderer {
  public:
    explicit SharedFrameRenderer(D3D11ImagePipeline &);
    // The returned canvas is a frame-scoped pool surface (valid until the
    // pipeline's next beginFrame()).
    GpuImage render(const FrameScene &, const SharedFrameRenderResources &,
                    const GpuImage *over = nullptr);
    // SharedFrameCompositor.composite: renders over the prepared or freshly
    // lowered background and crops to the canvas.
    GpuImage composite(const FrameRenderPlan &, const SharedFrameRenderResources &);
    GpuImage backgroundImage(const FrameBackgroundScene &, QSize canvas,
                             const GpuImage *wallpaper, double time);
    SharedFrameBackground &background() {
        return m_background;
    }

    static QSize canvasPixels(QSizeF canvas);
    static bool isIdentityProjection(const FrameScreenScene &, double tolerance = .35);
    static CompositionRect sourceCropRect(QSizeF sourceSize, NormalizedCrop crop);
    static std::optional<CompositionRect> cameraSourceCropRect(QSizeF sourceSize,
                                                               const CameraContentFillLayout &);
    static std::optional<SharedFrameCursorLayer> cursorLayer(QSizeF sourceSize,
                                                             const FrameCursorScene &);

    qsizetype cachedMaskCount() const {
        return m_masks.size();
    }
    qint64 cachedMaskBytes() const {
        return m_maskCost;
    }
    qsizetype cachedTextCount() const {
        return m_texts.size();
    }
    void resetCaches();

  private:
    struct CachedTexture {
        GpuImage image;
        int width = 0, height = 0, cap = 0;
        qint64 bytes = 0;
        quint64 used = 0;
    };
    struct TextImage {
        GpuImage image;
        QSizeF size;
    };
    D3D11ImagePipeline &m_gpu;
    SharedFrameBackground m_background;
    QHash<QString, CachedTexture> m_masks, m_texts, m_lastHtmlByClip;
    qint64 m_maskCost = 0, m_textCost = 0;
    quint64 m_tick = 0;

    GpuMask roundedMask(CompositionRect rect, double radius);
    GpuMask boxMask(CompositionRect rect) const;
    std::optional<TextImage> textImage(const QString &text, HexColor color, double fontSize,
                                       bool medium);
    GpuImage applyingMosaics(const QVector<FrameMosaicScene> &, const GpuImage &source);
    bool renderScreen(GpuImage &target, const FrameScene &, const SharedFrameRenderResources &,
                      bool attachCursor, double visibility);
    void drawScreenChrome(GpuImage &target, const FrameScreenChromeScene &,
                          const QTransform &coordinateTransform, const QTransform &targetToLayer);
    void drawCursor(GpuImage &target, const SharedFrameCursorLayer &, const GpuImage &sprite,
                    const QTransform &targetToLayer);
    // The mask layer is shifted by the shadow offset, blurred and coloured;
    // the coloured layer is clipped to the canvas (in target coordinates).
    void drawShadow(GpuImage &target, const FrameShadow &, GpuLayer maskLayer,
                    CompositionRect canvas);
    void applyingFocusEffect(GpuImage &result, const FrameScene &, const GpuImage &source);
    void applyingSpotlights(GpuImage &result, const FrameScene &, const GpuImage &source);
    GpuImage renderCamera(const FrameCameraScene &, const GpuImage &source, QSize canvas,
                          double visibility,
                          const QVector<CameraBeautyFaceRegion> &faceRegions,
                          const std::optional<NormalizedCrop> &cameraContentCrop = std::nullopt);
    void renderSticker(GpuImage &target, const GpuImage &source, const FrameStickerScene &,
                       CompositionRect canvas);
    void renderSubtitle(GpuImage &target, const FrameSubtitleScene &, CompositionRect canvas,
                        double stackOffsetY);
    void renderAnimation(GpuImage &target, const FrameAnimationScene &, CompositionRect canvas,
                         bool allowBlockingHtmlRender = true);
    void renderKeyboardHint(GpuImage &target, const FrameKeyboardHintScene &,
                            CompositionRect canvas, bool hasBottomSubtitle);
};
} // namespace dogsc
