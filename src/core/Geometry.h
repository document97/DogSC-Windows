// Source: RecorderCore/CompositionScene.swift and ScreenProjection.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include <array>
#include <optional>
namespace dogsc {
struct CompositionPoint {
    double x = 0, y = 0;
    bool operator==(const CompositionPoint &) const = default;
};
struct CompositionRect {
    double x = 0, y = 0, width = 0, height = 0;
    double maxX() const {
        return x + width;
    }
    double maxY() const {
        return y + height;
    }
    double midX() const {
        return x + width / 2;
    }
    double midY() const {
        return y + height / 2;
    }
    bool operator==(const CompositionRect &) const = default;
};
struct ProjectedScreenQuad;
class ProjectedScreenPointMapper {
  public:
    static std::optional<ProjectedScreenPointMapper> create(const ProjectedScreenQuad &quad,
                                                            CompositionRect source);
    std::optional<CompositionPoint> project(CompositionPoint point) const;
    std::optional<CompositionPoint> unproject(CompositionPoint point) const;

  private:
    CompositionRect sourceRect;
    CompositionPoint topLeft;
    double a = 0, b = 0, d = 0, e = 0, perspectiveX = 0, perspectiveY = 0;
};
struct ProjectedScreenQuad {
    bool operator==(const ProjectedScreenQuad &) const = default;
    CompositionPoint topLeft, topRight, bottomRight, bottomLeft;
    std::array<CompositionPoint, 4> corners() const {
        return {topLeft, topRight, bottomRight, bottomLeft};
    }
    CompositionRect bounds() const;
    CompositionPoint center() const;
    CompositionPoint resizeHandlePoint() const {
        return bottomRight;
    }
    std::optional<ProjectedScreenPointMapper> projector(CompositionRect source) const;
    std::optional<CompositionPoint> project(CompositionPoint point, CompositionRect source) const;
    double semanticResizeDelta(CompositionPoint translation, double referenceLength) const;
    bool contains(CompositionPoint point, double tolerance = 0.000001) const;
};
ProjectedScreenQuad projectScreen(CompositionRect rect, double rotationX, double rotationY,
                                  double rotationZ, double perspective,
                                  std::optional<CompositionPoint> anchor = std::nullopt);
struct CameraContentFillLayout {
    bool operator==(const CameraContentFillLayout &) const = default;
    CompositionRect source, target, destination, visibleSource;
    double scale;
    double mirrorAxisX() const {
        return target.midX();
    }
    CompositionPoint destinationPoint(CompositionPoint point, bool mirrored) const;
};
std::optional<CameraContentFillLayout> cameraContentFill(double width, double height,
                                                         CompositionRect target,
                                                         CompositionPoint focus = {0.5, 0.5},
                                                         double contentScale = 1);
} // namespace dogsc
