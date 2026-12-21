// Ports DogSCApp/CameraBeautyRenderer.swift (609e0917) natural skin-masked
// frequency-separation smoothing, cool-rosy whitening, soft face+neck region
// masking, and temporal track continuity for Windows preview and export.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "ProjectStyle.h"
#include <QImage>
#include <QVector>
#include <optional>

namespace dogsc {

inline constexpr int kMaxCameraBeautyFaceRegions = 4;

// Normalized top-left UV [0, 1] x [0, 1] soft elliptical face region.
// Shared identically between CPU fallback and D3D11 HLSL ConstantBuffer.
struct CameraBeautyFaceRegion {
    bool operator==(const CameraBeautyFaceRegion &) const = default;
    float centerX = 0.5f;
    float centerY = 0.5f;
    float radiusX = 0.0f;
    float radiusY = 0.0f;
    float opacity = 1.0f;

    bool isValid() const {
        return radiusX > 0.001f && radiusY > 0.001f && opacity > 0.001f;
    }

    // Converts a normalized top-left face bounding box [0, 1] into a soft
    // face ellipse (forehead through chin); neck bridge is derived automatically.
    static CameraBeautyFaceRegion fromNormalizedBox(float x, float y, float width, float height,
                                                    float opacity = 1.0f);
};

// Pure C++ deterministic temporal smoother for face regions:
// EMA position/size stabilization with stationary deadband, ~0.45 s occlusion
// grace period, and smooth fade-in / fade-out to avoid edge pumping.
class CameraBeautyRegionContinuity {
  public:
    struct Track {
        CameraBeautyFaceRegion region;
        CameraBeautyFaceRegion target;
        double lastDetection = 0.0;
    };

    QVector<CameraBeautyFaceRegion>
    update(double timeSeconds, const std::optional<QVector<CameraBeautyFaceRegion>> &detected);
    QVector<CameraBeautyFaceRegion> activeRegions() const;
    void reset();
    bool hasSeenFace() const {
        return m_hasSeenFace;
    }

  private:
    QVector<Track> m_tracks;
    std::optional<double> m_lastTime;
    bool m_hasSeenFace = false;
};

// Evaluates the upstream 609e0917 wide sRGB YCbCr skin-chroma gate multiplied
// by dark-feature protection smoothstep(0.055, 0.19, luma).
float cameraBeautySkinWeight(int r, int g, int b);

// Evaluates the soft feathered union of face ellipses + downward neck bridges
// at normalized top-left UV (u, v) in [0, 1]. Returns 0 when `regions` is empty.
float cameraBeautyFaceMaskWeight(float u, float v, const QVector<CameraBeautyFaceRegion> &regions);

// Legacy helper retained for API compatibility: evaluates highlight-safe lift [0, 1].
float cameraBeautyToneCurve(float x, float whitening);

// Applies upstream 609e0917 natural beauty (wide YCbCr + darkProtect +
// edge-preserving frequency-separation smoothing + shadow-guarded cool-rosy
// whitening). When `faceRegions` is non-empty, restricts the effect strictly to
// the soft face+neck union so background pixels stay 100% unchanged; when empty,
// safely falls back to the skin-chroma + dark-feature gate.
// Returns `source` unchanged if !settings.isEnabled().
QImage applyCameraBeauty(const QImage &source, const CameraBeautySettings &settings,
                         const QVector<CameraBeautyFaceRegion> &faceRegions = {});

} // namespace dogsc
