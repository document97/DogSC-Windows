// Windows lowering infrastructure for DogSC's shared renderer. MIT; see LICENSE.
#pragma once
#include "SharedGpuFrame.h"
#include "core/CameraBeauty.h"
#include "core/Geometry.h"
#include "core/ScreenOptics.h"
#include <QColor>
#include <QImage>
#include <QTransform>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <memory>
#include <optional>
#include <wrl/client.h>
namespace dogsc {
struct GpuImage {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
    QSize size;
    bool premultiplied = false;
    // The rectangle the pixels cover in the coordinate space of the drawing
    // that owns them (the output canvas unless stated otherwise). Empty means
    // one unit per pixel from the origin. Reduced-resolution intermediates,
    // such as wide blurs, keep their full logical extent.
    CompositionRect extent;
    CompositionRect area() const {
        return extent.width > 0 && extent.height > 0
                   ? extent
                   : CompositionRect{0, 0, double(size.width()), double(size.height())};
    }
    bool isValid() const {
        return view != nullptr;
    }
};
// An uploaded ContinuousCornerMaskRaster placed at `rect` in layer space. A
// mask without an atlas is the plain rectangle with antialiased edges.
struct GpuMask {
    GpuImage atlas;
    CompositionRect rect;
    int width = 0, height = 0, cap = 0;
};
struct GpuGradient {
    enum class Kind {
        linear,   // color0 at start, color1 at end, clamped beyond
        radial,   // color0 inside radius0 of start, color1 beyond radius1
        gaussian, // color0 at start falling to color1 with radius
        band      // 1 within radius0 of the line through start with normal `end`,
                  // falling linearly to 0 across radius1 (a two-sided linear ramp)
    };
    Kind kind = Kind::linear;
    QPointF start, end;
    double radius0 = 0, radius1 = 0;
    QColor color0{Qt::white}, color1{Qt::transparent};
};
struct GpuLayer {
    GpuImage image;
    CompositionRect destination;
    CompositionRect normalizedSource{0, 0, 1, 1};
    // Maps target coordinates to layer coordinates (projective). For a
    // perspective screen this is the inverse of the authored homography.
    QTransform canvasToLayer;
    GpuImage coverage;
    CompositionRect coverageRect;
    QColor color{Qt::white};
    double opacity = 1;
    bool mirrored = false;
    // Coverage terms, multiplied: mask * mask2 * (1 - cutout) * canvasMask.
    std::optional<GpuMask> mask, mask2, cutout;
    // A target-space image whose alpha masks this layer (inverted on request).
    GpuImage canvasMask;
    bool invertCanvasMask = false;
    std::optional<GpuGradient> gradient;
    // clampedToExtent: edge source pixels continue beyond the destination.
    bool clampsSource = false;
    // A color or gradient covering the whole target instead of `destination`.
    bool unbounded = false;
    // Layer-space hard clip (Core Image cropped(to:)).
    std::optional<CompositionRect> clip;
    // Black of this opacity laid over the layer's own color (mix only).
    double dimming = 0;
};
class D3D11ImagePipeline {
  public:
    // Supplying Qt's D3D11 device allows native texture ownership without a CPU round trip.
    explicit D3D11ImagePipeline(ID3D11Device *device = nullptr);
    ~D3D11ImagePipeline();
    D3D11ImagePipeline(const D3D11ImagePipeline &) = delete;
    D3D11ImagePipeline &operator=(const D3D11ImagePipeline &) = delete;
    GpuImage upload(const QImage &);
    GpuImage uploadCoverage(const QImage &gray8);
    // Linear one-channel coverage (Alpha8 or Grayscale8 bytes, no conversion).
    GpuImage uploadMask(const QImage &alpha8);
    GpuImage transparent(QSize);
    GpuImage composite(QSize, const QVector<GpuLayer> &, QColor background = Qt::transparent);
    GpuImage composite(const GpuImage &background, const QVector<GpuLayer> &);
    GpuImage repeatOverlay(const GpuImage &background, const GpuImage &tile, QSizeF period,
                           QPointF translation = {});
    GpuImage gaussianBlur(const GpuImage &, double sigma);
    QImage readback(const GpuImage &);
    // Converts linear premultiplied GPU image directly to limited-range BT.709 NV12
    // on the GPU (Y R8_UNORM + UV R8G8_UNORM) and copies 1.5 bytes/px into `destination`.
    void readbackNv12(const GpuImage &, QSize encodedSize, uchar *destination);
    ID3D11Device *device() const;
    ID3D11DeviceContext *context() const;
    quint64 adapterLuid() const;
    static std::optional<QTransform> inverseProjection(const ProjectedScreenQuad &,
                                                       CompositionRect plane);

    // MARK: frame-scoped drawing
    // Intermediates come from a pool and stay valid until the next
    // beginFrame(); anything kept longer must use the allocating calls above.
    void beginFrame();
    GpuImage frameSurface(QSize pixels, CompositionRect extent = {});
    // A video frame uploaded into the pool (sRGB decode + premultiply).
    GpuImage uploadFrame(const QImage &);
    // Zero-copy GPU-to-GPU import of a DXGI shared video frame (sRGB decode + premultiply).
    // Returns an invalid GpuImage if the handle is invalid or on a different adapter LUID.
    GpuImage importSharedFrame(const SharedGpuFrame &frame);
    // A cleared frame-scoped surface.
    GpuImage transparentFrame(QSize pixels, CompositionRect extent = {});
    // Keeps a frame-scoped result beyond the next beginFrame().
    GpuImage persistentCopy(const GpuImage &);
    enum class Blend { over, replace };
    void draw(GpuImage &target, const GpuLayer &, Blend = Blend::over);
    // A new surface: base * (1 - k) + layer * k, where k is the layer's
    // coverage times opacity and the layer color is not itself masked.
    GpuImage mix(const GpuImage &base, const GpuLayer &);
    // Gaussian of standard deviation `sigma` in extent units. Wide blurs run
    // on a reduced-resolution copy that keeps the source extent. Edges either
    // continue (clampedToExtent) or fade to transparent.
    GpuImage blur(const GpuImage &, double sigma, bool clampEdges);
    // Single-pass GPU natural camera beauty (upstream 609e0917 formula +
    // optional soft face+neck region mask). Returns `source` unchanged if
    // !settings.isEnabled().
    GpuImage applyCameraBeauty(const GpuImage &source, const CameraBeautySettings &settings,
                               const QVector<CameraBeautyFaceRegion> &faceRegions = {});
    // Combined single-pass GPU screen optics (diagonal/radial DOF, vignette,
    // 6 lens textures) and non-destructive per-scene color grading.
    // Returns `source` unchanged (zero-cost skip) when all effects are off/neutral.
    GpuImage applyScreenOptics(const GpuImage &source, const ScreenLook &look,
                               const PictureColor &color, CompositionPoint focus = {0.5, 0.5},
                               double magnification = 1.0, double time = 0.0);
    // 9-tap quadratic flow physical screen motion blur. Zero-cost skip when inactive.
    GpuImage applyScreenExposure(const GpuImage &source, const ScreenExposure &exposure);
    // Resample `source` into a new pooled surface covering `extent`.
    GpuImage resample(const GpuImage &source, QSize pixels, CompositionRect extent);
    // Encodes the linear premultiplied image into an 8-bit RGBA texture.
    void present(const GpuImage &, ID3D11Texture2D *target);
    qsizetype pooledSurfaceCount() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace dogsc
