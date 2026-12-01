#include "Geometry.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
namespace dogsc {
namespace {
bool finite(CompositionPoint p) {
    return std::isfinite(p.x) && std::isfinite(p.y);
}
bool finite(CompositionRect r) {
    return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
           std::isfinite(r.height);
}
double cross(CompositionPoint a, CompositionPoint b, CompositionPoint p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
bool onSegment(CompositionPoint p, CompositionPoint a, CompositionPoint b, double tolerance) {
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    if (length <= tolerance * tolerance)
        return std::hypot(p.x - a.x, p.y - a.y) <= tolerance;
    const double parameter = ((p.x - a.x) * dx + (p.y - a.y) * dy) / length;
    if (parameter < -tolerance || parameter > 1 + tolerance)
        return false;
    return std::hypot(p.x - a.x - parameter * dx, p.y - a.y - parameter * dy) <= tolerance;
}
} // namespace
std::optional<ProjectedScreenPointMapper>
ProjectedScreenPointMapper::create(const ProjectedScreenQuad &q, CompositionRect r) {
    if (!finite(r) || r.width <= 0 || r.height <= 0)
        return std::nullopt;
    for (auto p : q.corners())
        if (!finite(p))
            return std::nullopt;
    const double dx1 = q.topRight.x - q.bottomRight.x, dx2 = q.bottomLeft.x - q.bottomRight.x;
    const double dx3 = q.topLeft.x - q.topRight.x + q.bottomRight.x - q.bottomLeft.x;
    const double dy1 = q.topRight.y - q.bottomRight.y, dy2 = q.bottomLeft.y - q.bottomRight.y;
    const double dy3 = q.topLeft.y - q.topRight.y + q.bottomRight.y - q.bottomLeft.y;
    const double denominator = dx1 * dy2 - dx2 * dy1;
    ProjectedScreenPointMapper m;
    if (std::abs(dx3) > 1e-9 || std::abs(dy3) > 1e-9) {
        if (std::abs(denominator) <= 1e-9)
            return std::nullopt;
        m.perspectiveX = (dx3 * dy2 - dx2 * dy3) / denominator;
        m.perspectiveY = (dx1 * dy3 - dx3 * dy1) / denominator;
    }
    m.sourceRect = r;
    m.topLeft = q.topLeft;
    m.a = q.topRight.x - q.topLeft.x + m.perspectiveX * q.topRight.x;
    m.b = q.bottomLeft.x - q.topLeft.x + m.perspectiveY * q.bottomLeft.x;
    m.d = q.topRight.y - q.topLeft.y + m.perspectiveX * q.topRight.y;
    m.e = q.bottomLeft.y - q.topLeft.y + m.perspectiveY * q.bottomLeft.y;
    return m;
}
std::optional<CompositionPoint> ProjectedScreenPointMapper::project(CompositionPoint p) const {
    if (!finite(p))
        return std::nullopt;
    const double x = (p.x - sourceRect.x) / sourceRect.width,
                 y = (p.y - sourceRect.y) / sourceRect.height;
    const double divisor = perspectiveX * x + perspectiveY * y + 1;
    if (!std::isfinite(divisor) || std::abs(divisor) <= 1e-9)
        return std::nullopt;
    CompositionPoint projected{(a * x + b * y + topLeft.x) / divisor,
                               (d * x + e * y + topLeft.y) / divisor};
    return finite(projected) ? std::optional{projected} : std::nullopt;
}
std::optional<CompositionPoint> ProjectedScreenPointMapper::unproject(CompositionPoint p) const {
    if (!finite(p))
        return std::nullopt;
    const double aa = a - p.x * perspectiveX, bb = b - p.x * perspectiveY,
                 dd = d - p.y * perspectiveX, ee = e - p.y * perspectiveY;
    const double determinant = aa * ee - bb * dd;
    if (std::abs(determinant) <= 1e-9)
        return std::nullopt;
    const double x = p.x - topLeft.x, y = p.y - topLeft.y;
    CompositionPoint result{sourceRect.x + (x * ee - bb * y) / determinant * sourceRect.width,
                            sourceRect.y + (aa * y - x * dd) / determinant * sourceRect.height};
    return finite(result) ? std::optional{result} : std::nullopt;
}
CompositionRect ProjectedScreenQuad::bounds() const {
    auto c = corners();
    double minX = c[0].x, maxX = c[0].x, minY = c[0].y, maxY = c[0].y;
    for (auto p : c) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    return {minX, minY, std::max(maxX - minX, 0.0), std::max(maxY - minY, 0.0)};
}
CompositionPoint ProjectedScreenQuad::center() const {
    CompositionPoint center;
    for (auto p : corners()) {
        center.x += p.x / 4;
        center.y += p.y / 4;
    }
    return center;
}
std::optional<ProjectedScreenPointMapper> ProjectedScreenQuad::projector(CompositionRect r) const {
    return ProjectedScreenPointMapper::create(*this, r);
}
std::optional<CompositionPoint> ProjectedScreenQuad::project(CompositionPoint p,
                                                             CompositionRect r) const {
    auto m = projector(r);
    return m ? m->project(p) : std::nullopt;
}
double ProjectedScreenQuad::semanticResizeDelta(CompositionPoint t, double referenceLength) const {
    if (!finite(t) || !std::isfinite(referenceLength))
        return 0;
    const double dx = bottomRight.x - topLeft.x, dy = bottomRight.y - topLeft.y,
                 length = std::hypot(dx, dy);
    if (length <= 1e-6)
        return 0;
    const double ux = dx / length, uy = dy / length;
    return (t.x * ux + t.y * uy) * (std::abs(ux) + std::abs(uy)) / std::max(referenceLength, 1.0);
}
bool ProjectedScreenQuad::contains(CompositionPoint p, double tolerance) const {
    if (!finite(p) || !std::isfinite(tolerance))
        return false;
    const auto c = corners();
    for (auto v : c)
        if (!finite(v))
            return false;
    const double epsilon = std::max(tolerance, 0.0);
    double area = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        auto start = c[i], end = c[(i + 1) % c.size()];
        area += start.x * end.y - end.x * start.y;
    }
    if (std::abs(area) <= epsilon)
        return false;
    int winding = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        auto a = c[i], b = c[(i + 1) % c.size()];
        if (onSegment(p, a, b, epsilon))
            return true;
        if (a.y <= p.y) {
            if (b.y > p.y && cross(a, b, p) > epsilon)
                ++winding;
        } else if (b.y <= p.y && cross(a, b, p) < -epsilon)
            --winding;
    }
    return winding != 0;
}
ProjectedScreenQuad projectScreen(CompositionRect r, double rotationX, double rotationY,
                                  double rotationZ, double perspective,
                                  std::optional<CompositionPoint> anchor) {
    const auto pivot = anchor && finite(*anchor) ? *anchor : CompositionPoint{r.midX(), r.midY()};
    const double maximumDimension = std::max({r.width, r.height, 1.0}),
                 depth = std::clamp(perspective, 0.0, 2.0);
    const double distance = depth > 0 ? maximumDimension * 2 / std::max(depth, 0.0001)
                                      : std::numeric_limits<double>::infinity();
    const double rx = rotationX * std::numbers::pi / 180, ry = rotationY * std::numbers::pi / 180,
                 rz = rotationZ * std::numbers::pi / 180;
    auto point = [&](double x, double y) {
        const double afterX = y * std::cos(rx), zAfterX = y * std::sin(rx);
        const double afterY = x * std::cos(ry) + zAfterX * std::sin(ry),
                     zAfterY = -x * std::sin(ry) + zAfterX * std::cos(ry);
        const double xx = afterY * std::cos(rz) - afterX * std::sin(rz),
                     yy = afterY * std::sin(rz) + afterX * std::cos(rz);
        const double scale =
            std::isfinite(distance) ? distance / std::max(distance - zAfterY, distance * 0.12) : 1;
        return CompositionPoint{pivot.x + xx * scale, pivot.y + yy * scale};
    };
    const double w = std::max(r.width, 0.0), h = std::max(r.height, 0.0);
    return {point(r.x - pivot.x, r.y - pivot.y), point(r.x + w - pivot.x, r.y - pivot.y),
            point(r.x + w - pivot.x, r.y + h - pivot.y), point(r.x - pivot.x, r.y + h - pivot.y)};
}
std::optional<CameraContentFillLayout> cameraContentFill(double width, double height,
                                                         CompositionRect target,
                                                         CompositionPoint focus,
                                                         double contentScale) {
    if (!std::isfinite(width) || !std::isfinite(height) || !finite(target) || width <= 0 ||
        height <= 0 || target.width <= 0 || target.height <= 0)
        return std::nullopt;
    const double zoom = std::clamp(std::isfinite(contentScale) ? contentScale : 1, 1.0, 4.0);
    const double scale = std::max(target.width / width, target.height / height) * 1.01 * zoom;
    const double vx = target.width / scale, vy = target.height / scale;
    const double fx = std::clamp(std::isfinite(focus.x) ? focus.x : 0.5, 0.0, 1.0),
                 fy = std::clamp(std::isfinite(focus.y) ? focus.y : 0.5, 0.0, 1.0);
    CompositionRect visible{(width - vx) * fx, (height - vy) * fy, vx, vy};
    return CameraContentFillLayout{
        {0, 0, width, height},
        target,
        {target.x - visible.x * scale, target.y - visible.y * scale, width * scale, height * scale},
        visible,
        scale};
}
CompositionPoint CameraContentFillLayout::destinationPoint(CompositionPoint p,
                                                           bool mirrored) const {
    const double x = mirrored ? source.x + source.width - (p.x - source.x) : p.x;
    return {destination.x + (x - source.x) * scale, destination.y + (p.y - source.y) * scale};
}
} // namespace dogsc
