#include "ContinuousCornerMask.h"
#include <QPainter>
#include <cmath>
namespace dogsc::ContinuousCornerMask {
namespace {
// The continuous transition reaches 1.52866 radii along each edge.
constexpr double reach = 1.52866483;
} // namespace
QPainterPath path(QSizeF size, double radius) {
    const double w = size.width(), h = size.height();
    QPainterPath p;
    if (radius <= 0) {
        p.addRect(0, 0, w, h);
        return p;
    }
    if (radius * reach > std::min(w, h) / 2) {
        p.addRoundedRect(0, 0, w, h, radius, radius);
        return p;
    }
    const double r = radius;
    auto tl = [&](double x, double y) { return QPointF(x * r, y * r); };
    auto tr = [&](double x, double y) { return QPointF(w - x * r, y * r); };
    auto br = [&](double x, double y) { return QPointF(w - x * r, h - y * r); };
    auto bl = [&](double x, double y) { return QPointF(x * r, h - y * r); };
    p.moveTo(tl(1.52866483, 0));
    p.lineTo(tr(1.52866471, 0));
    p.cubicTo(tr(1.08849323, 0), tr(0.86840689, 0), tr(0.63149399, 0.07491100));
    p.cubicTo(tr(0.37282392, 0.16641313), tr(0.16641313, 0.37282392), tr(0.07491176, 0.63149399));
    p.cubicTo(tr(0, 0.86840689), tr(0, 1.08849323), tr(0, 1.52866483));
    p.lineTo(br(0, 1.52866471));
    p.cubicTo(br(0, 1.08849323), br(0, 0.86840689), br(0.07491100, 0.63149399));
    p.cubicTo(br(0.16641313, 0.37282392), br(0.37282392, 0.16641313), br(0.63149399, 0.07491176));
    p.cubicTo(br(0.86840689, 0), br(1.08849323, 0), br(1.52866483, 0));
    p.lineTo(bl(1.52866471, 0));
    p.cubicTo(bl(1.08849323, 0), bl(0.86840689, 0), bl(0.63149399, 0.07491100));
    p.cubicTo(bl(0.37282392, 0.16641313), bl(0.16641313, 0.37282392), bl(0.07491176, 0.63149399));
    p.cubicTo(bl(0, 0.86840689), bl(0, 1.08849323), bl(0, 1.52866483));
    p.lineTo(tl(0, 1.52866471));
    p.cubicTo(tl(0, 1.08849323), tl(0, 0.86840689), tl(0.07491100, 0.63149399));
    p.cubicTo(tl(0.16641313, 0.37282392), tl(0.37282392, 0.16641313), tl(0.63149399, 0.07491176));
    p.cubicTo(tl(0.86840689, 0), tl(1.08849323, 0), tl(1.52866483, 0));
    p.closeSubpath();
    return p;
}
QPainterPath shapePath(QSizeF size, double radius) {
    const double clamped = std::min(radius, std::min(size.width(), size.height()) / 2);
    if (clamped >= std::min(size.width(), size.height()) / 2 &&
        std::abs(size.width() - size.height()) < .5) {
        QPainterPath ellipse;
        ellipse.addEllipse(QRectF(QPointF(0, 0), size));
        return ellipse;
    }
    return path(size, clamped);
}
ContinuousCornerMaskRaster rasterize(QSizeF size, double radius) {
    ContinuousCornerMaskRaster raster;
    if (!(size.width() > 0) || !(size.height() > 0))
        return raster;
    const double clamped = std::min(std::max(radius, 0.0), std::min(size.width(), size.height()) / 2);
    raster.width = std::max(int(std::ceil(size.width())), 1);
    raster.height = std::max(int(std::ceil(size.height())), 1);
    const int cap = int(std::ceil(clamped * 2 + 2));
    const bool atlas =
        clamped > 0 && raster.width > cap * 2 + 2 && raster.height > cap * 2 + 2;
    raster.cap = atlas ? cap : 0;
    const int drawingWidth = atlas ? cap * 2 + 2 : raster.width;
    const int drawingHeight = atlas ? cap * 2 + 2 : raster.height;
    raster.coverage = QImage(drawingWidth, drawingHeight, QImage::Format_Alpha8);
    raster.coverage.fill(0);
    const auto shape = shapePath(size, clamped);
    QPainter painter(&raster.coverage);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    if (atlas) {
        // Sample all nine regions from the original path. Integer translations
        // keep the far edges' fractional coverage; corners are never rescaled.
        const int origins[3]{0, cap, cap + 2}, lengths[3]{cap, 2, cap};
        for (int x = 0; x < 3; ++x)
            for (int y = 0; y < 3; ++y) {
                painter.save();
                painter.setClipRect(origins[x], origins[y], lengths[x], lengths[y]);
                painter.translate(x == 2 ? drawingWidth - raster.width : 0,
                                  y == 2 ? drawingHeight - raster.height : 0);
                painter.drawPath(shape);
                painter.restore();
            }
    } else {
        painter.drawPath(shape);
    }
    return raster;
}
QString cacheKey(QSizeF size, double radius) {
    const double clamped = std::min(radius, std::min(size.width(), size.height()) / 2);
    return QStringLiteral("%1x%2@%3")
        .arg(size.width(), 0, 'g', 17)
        .arg(size.height(), 0, 'g', 17)
        .arg(clamped, 0, 'g', 17);
}
} // namespace dogsc::ContinuousCornerMask
