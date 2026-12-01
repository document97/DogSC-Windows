// DogSCApp/ContinuousCornerMask.swift. Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#pragma once
#include "core/Geometry.h"
#include <QImage>
#include <QPainterPath>
namespace dogsc {
// Coverage for one continuous-corner (squircle) rounded rectangle. Only the
// four corners carry changing coverage, so wide shapes rasterize a compact
// nine-part atlas: `cap` pixels of each corner plus a two-pixel straight band
// that the sampler stretches. `cap == 0` means the image is the full mask.
struct ContinuousCornerMaskRaster {
    QImage coverage; // Format_Alpha8, top-left origin
    int width = 0, height = 0; // ceil of the authored size
    int cap = 0;
    qint64 cost() const {
        return qint64(coverage.bytesPerLine()) * coverage.height();
    }
};
namespace ContinuousCornerMask {
// SwiftUI RoundedRectangle(style: .continuous) path in (0, 0, size). Large
// radii, whose continuous transition no longer fits, use circular arcs.
QPainterPath path(QSizeF size, double radius);
// Square shapes at full radius are drawn as an ellipse, as in the source.
QPainterPath shapePath(QSizeF size, double radius);
ContinuousCornerMaskRaster rasterize(QSizeF size, double radius);
// Cache key: fractional edges and radii affect coverage, so never reuse a
// neighbouring animation frame's mask.
QString cacheKey(QSizeF size, double radius);
} // namespace ContinuousCornerMask
} // namespace dogsc
