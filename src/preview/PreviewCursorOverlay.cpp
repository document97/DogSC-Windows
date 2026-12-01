#include "PreviewCursorOverlay.h"
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <cmath>
namespace dogsc {
namespace {
QColor color(HexColor hex, double alpha) {
    QColor result(int((hex.rgb24 >> 16) & 0xFF), int((hex.rgb24 >> 8) & 0xFF),
                  int(hex.rgb24 & 0xFF));
    result.setAlphaF(float(std::clamp(alpha, 0.0, 1.0)));
    return result;
}
double viewScale(const QTransform &t) {
    return std::max(std::hypot(t.m11(), t.m12()), std::hypot(t.m21(), t.m22()));
}
// Separable gaussian over the alpha channel of a single-colour mask.
QImage blurredAlpha(const QImage &mask, double sigma) {
    if (!(sigma > .25))
        return mask;
    const int radius = std::max(int(std::ceil(sigma * 3)), 1);
    QVector<float> kernel(2 * radius + 1);
    float sum = 0;
    for (int i = -radius; i <= radius; ++i)
        sum += kernel[i + radius] = float(std::exp(-(i * i) / (2 * sigma * sigma)));
    for (auto &value : kernel)
        value /= sum;
    const int w = mask.width(), h = mask.height();
    QVector<float> alpha(qsizetype(w) * h), pass(qsizetype(w) * h);
    for (int y = 0; y < h; ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(mask.constScanLine(y));
        for (int x = 0; x < w; ++x)
            alpha[y * w + x] = qAlpha(line[x]) / 255.f;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float value = 0;
            for (int k = -radius; k <= radius; ++k)
                value += alpha[y * w + std::clamp(x + k, 0, w - 1)] *
                         ((x + k < 0 || x + k >= w) ? 0 : kernel[k + radius]);
            pass[y * w + x] = value;
        }
    QImage result(w, h, QImage::Format_Alpha8);
    for (int y = 0; y < h; ++y) {
        auto *line = result.scanLine(y);
        for (int x = 0; x < w; ++x) {
            float value = 0;
            for (int k = -radius; k <= radius; ++k)
                value += ((y + k < 0 || y + k >= h) ? 0 : pass[(y + k) * w + x] * kernel[k + radius]);
            line[x] = uchar(std::clamp(value, 0.f, 1.f) * 255 + .5f);
        }
    }
    return result;
}
// CALayer shadow: the layer's own alpha, blurred, tinted and offset beneath.
// Core Animation's shadowRadius is treated as twice the gaussian sigma.
QImage withShadow(const QImage &content, QColor shadowColor, double opacity, double radiusPixels,
                  QPointF offsetPixels) {
    if (!(opacity > 0))
        return content;
    QImage mask(content.size(), QImage::Format_ARGB32_Premultiplied);
    mask.fill(Qt::transparent);
    {
        QPainter painter(&mask);
        painter.drawImage(0, 0, content);
    }
    const auto blurred = blurredAlpha(mask, radiusPixels / 2);
    QImage tinted(content.size(), QImage::Format_ARGB32_Premultiplied);
    tinted.fill(Qt::transparent);
    {
        QPainter painter(&tinted);
        painter.setOpacity(opacity);
        painter.drawImage(offsetPixels, blurred.convertToFormat(QImage::Format_ARGB32_Premultiplied));
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(tinted.rect(), shadowColor);
    }
    QPainter painter(&tinted);
    painter.drawImage(0, 0, content);
    return tinted;
}
QImage canvas(QSize pixels) {
    QImage image(pixels.expandedTo({1, 1}), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    return image;
}
// One ring or disc of `diameter` layer units, with its optional glow.
PreviewOverlayLayer shapeLayer(double diameter, bool filled, double lineWidth, QColor fill,
                               double glowRadius, double glowOpacity, const QTransform &transform,
                               double backingScale) {
    PreviewOverlayLayer layer;
    const double pad = std::ceil(glowRadius * 1.5 + lineWidth + 1);
    layer.bounds = QRectF(-pad, -pad, diameter + 2 * pad, diameter + 2 * pad);
    layer.transform = transform;
    const double scale = viewScale(transform) * backingScale;
    const QSize pixels(int(std::ceil(layer.bounds.width() * scale)),
                       int(std::ceil(layer.bounds.height() * scale)));
    auto image = canvas(pixels);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(pixels.width() / layer.bounds.width(), pixels.height() / layer.bounds.height());
        painter.translate(pad, pad);
        const QRectF ellipse(0, 0, diameter, diameter);
        if (filled) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
        } else {
            painter.setPen(QPen(fill, lineWidth));
            painter.setBrush(Qt::NoBrush);
        }
        painter.drawEllipse(ellipse);
    }
    if (glowRadius > 0) {
        auto glow = fill;
        glow.setAlphaF(1);
        image = withShadow(image, glow, glowOpacity, glowRadius * scale, {});
    }
    layer.image = image;
    layer.visible = true;
    return layer;
}
} // namespace

PreviewCursorOverlayBuilder::PreviewCursorOverlayBuilder(Rasterizer rasterize)
    : m_rasterize(std::move(rasterize)) {}

void PreviewCursorOverlayBuilder::reset() {
    m_appearance.reset();
    m_contentsSignature.reset();
    m_bitmaps.reset();
    m_pointerImage = {};
    m_imageLayer = {};
}

std::optional<QTransform> PreviewCursorOverlayBuilder::projectedGeometry(
    const CompositionRect &rect, const ProjectedScreenPointMapper &projection, double scaleX,
    double scaleY, double rotationRadians, std::optional<CompositionPoint> rotationAnchor) {
    if (!(rect.width > 0) || !(rect.height > 0))
        return std::nullopt;
    const auto rotated = [&](CompositionPoint point) {
        if (!rotationAnchor || !std::isfinite(rotationRadians) ||
            std::abs(rotationRadians) <= .0001)
            return point;
        // Composition coordinates grow downward while the export canvas grows
        // upward; negating the angle keeps this layer identical to export.
        const double angle = -rotationRadians, c = std::cos(angle), s = std::sin(angle);
        const double dx = point.x - rotationAnchor->x, dy = point.y - rotationAnchor->y;
        return CompositionPoint{rotationAnchor->x + dx * c - dy * s,
                                rotationAnchor->y + dx * s + dy * c};
    };
    const auto view = [&](CompositionPoint point) -> std::optional<QPointF> {
        const auto projected = projection.project(rotated(point));
        if (!projected)
            return std::nullopt;
        return QPointF(projected->x * scaleX, projected->y * scaleY);
    };
    const auto bottomLeft = view({rect.x, rect.y + rect.height});
    const auto bottomRight = view({rect.x + rect.width, rect.y + rect.height});
    const auto topLeft = view({rect.x, rect.y});
    if (!bottomLeft || !bottomRight || !topLeft)
        return std::nullopt;
    // The same three corners as the Core Animation basis: the local patch
    // (0,0)-(w,h) lands on topLeft, bottomLeft and bottomRight exactly.
    const QPointF u = (*bottomRight - *bottomLeft) / rect.width;
    const QPointF v = (*bottomLeft - *topLeft) / rect.height;
    return QTransform(u.x(), u.y(), v.x(), v.y(), topLeft->x(), topLeft->y());
}

PreviewCursorOverlay PreviewCursorOverlayBuilder::update(const FrameScene &scene,
                                                         bool separatesCursor, QSizeF bounds,
                                                         double backingScale) {
    PreviewCursorOverlay overlay;
    if (!separatesCursor || !scene.cursor || !(scene.canvasSize.width() > 0) ||
        !(scene.canvasSize.height() > 0) || !(bounds.width() > 0) || !(bounds.height() > 0))
        return overlay;
    const auto &cursor = *scene.cursor;
    const double scaleX = bounds.width() / scene.canvasSize.width();
    const double scaleY = bounds.height() / scene.canvasSize.height();
    const auto &layout = cursor.layout;
    const auto projection = scene.screen.projectedQuad.projector(scene.screen.projectionRect());
    if (!projection)
        return overlay;
    const PreviewCursorOverlayAppearance appearance(cursor);
    if (m_appearance != appearance) {
        // The shadow is part of the pointer bitmap here; redraw it.
        m_appearance = appearance;
        m_contentsSignature.reset();
    }
    const CompositionRect imageRect{layout.origin.x, layout.origin.y, layout.size.width(),
                                    layout.size.height()};
    const auto imageTransform = projectedGeometry(imageRect, *projection, scaleX, scaleY,
                                                  cursor.rotationRadians, layout.pointer);
    if (!imageTransform)
        return overlay;
    // Rasterize at the exact on-screen pixel size so zooms stay crisp.
    const double pixelScale = viewScale(*imageTransform) * backingScale;
    const PreviewCursorContentsSignature signature{
        appearance.assetId,
        PreviewCursorContentsSignature::pixelDimension(layout.size.width() * pixelScale),
        PreviewCursorContentsSignature::pixelDimension(layout.size.height() * pixelScale)};
    if (m_contentsSignature != signature) {
        const auto contents = m_bitmaps.image(signature, [&] {
            return m_rasterize ? m_rasterize(signature.assetId, signature.width, signature.height)
                               : QImage();
        });
        if (contents.isNull()) {
            m_pointerImage = {};
            m_contentsSignature.reset();
            return overlay;
        }
        // Core Animation draws the pointer shadow; bake it into the bitmap
        // with enough margin, in the layer's own units.
        const auto shadow = appearance.shadow;
        const double opacity = shadow ? shadow->opacity : 0;
        const double radius = shadow ? shadow->radius : 0;
        const QPointF offset = shadow ? QPointF(shadow->offset.x, shadow->offset.y) : QPointF();
        const double unitsPerPixelX = layout.size.width() / signature.width;
        const double unitsPerPixelY = layout.size.height() / signature.height;
        const double margin = opacity > 0 ? std::ceil(radius * 1.5 + std::max(std::abs(offset.x()),
                                                                            std::abs(offset.y())))
                                          : 0;
        const int marginX = int(std::ceil(margin / unitsPerPixelX)),
                  marginY = int(std::ceil(margin / unitsPerPixelY));
        auto padded = canvas(contents.size() + QSize(2 * marginX, 2 * marginY));
        {
            QPainter painter(&padded);
            painter.drawImage(marginX, marginY, contents);
        }
        m_pointerImage = withShadow(padded, Qt::black, opacity, radius / unitsPerPixelX,
                                    {offset.x() / unitsPerPixelX, offset.y() / unitsPerPixelY});
        m_imageLayer.bounds = QRectF(-marginX * unitsPerPixelX, -marginY * unitsPerPixelY,
                                     m_pointerImage.width() * unitsPerPixelX,
                                     m_pointerImage.height() * unitsPerPixelY);
        m_contentsSignature = signature;
    }
    if (m_pointerImage.isNull())
        return overlay;
    m_imageLayer.image = m_pointerImage;
    m_imageLayer.transform = *imageTransform;
    m_imageLayer.visible = true;
    overlay.image = m_imageLayer;

    if (!cursor.isClicking)
        return overlay;
    const double progress = cursor.clickPhase ? cursor.clickPhase->progress : .25;
    const auto click = cursorClickGeometry(cursor.clickStyle, progress, layout.clickEffectHeight,
                                           cursor.clickOpacity, cursor.clickScale);
    if (!click)
        return overlay;
    const auto patch = [&](double diameter) {
        return CompositionRect{layout.pointer.x - diameter / 2, layout.pointer.y - diameter / 2,
                               diameter, diameter};
    };
    if (cursor.clickStyle == CursorClickEffectStyle::glow) {
        const double diameter = click->primaryDiameter;
        if (const auto transform = projectedGeometry(patch(diameter), *projection, scaleX, scaleY)) {
            PreviewOverlayLayer layer;
            layer.bounds = QRectF(0, 0, diameter, diameter);
            layer.transform = *transform;
            const double scale = viewScale(*transform) * backingScale;
            const QSize pixels(int(std::ceil(diameter * scale)), int(std::ceil(diameter * scale)));
            auto image = canvas(pixels);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            QRadialGradient gradient(QPointF(pixels.width() / 2.0, pixels.height() / 2.0),
                                     pixels.width() / 2.0 * std::sqrt(2.0));
            // CAGradientLayer radial from the centre to the corner (1,1),
            // clipped to the circle by the corner radius.
            gradient.setColorAt(0, color(appearance.clickColor, click->primaryOpacity));
            gradient.setColorAt(.48, color(appearance.clickColor, click->primaryOpacity * .40));
            gradient.setColorAt(1, color(appearance.clickColor, 0));
            painter.setPen(Qt::NoPen);
            painter.setBrush(gradient);
            painter.drawEllipse(QRectF(QPointF(), QSizeF(pixels)));
            painter.end();
            layer.image = image;
            layer.visible = true;
            overlay.gradient = layer;
        }
        return overlay;
    }
    if (click->primaryDiameter > 0 && click->primaryOpacity > .001)
        if (const auto transform =
                projectedGeometry(patch(click->primaryDiameter), *projection, scaleX, scaleY))
            overlay.primary = shapeLayer(click->primaryDiameter, click->primaryIsFilled,
                                         click->primaryLineWidth,
                                         color(appearance.clickColor, click->primaryOpacity),
                                         click->primaryGlowRadius,
                                         std::min(click->primaryOpacity * .75, .9), *transform,
                                         backingScale);
    // Spark dot, inner ring or inner bounce bubble.
    if (click->secondaryDiameter > 0 && click->secondaryOpacity > .001)
        if (const auto transform =
                projectedGeometry(patch(click->secondaryDiameter), *projection, scaleX, scaleY))
            overlay.secondary = shapeLayer(click->secondaryDiameter, click->secondaryIsFilled,
                                           click->secondaryLineWidth,
                                           color(appearance.clickColor, click->secondaryOpacity),
                                           click->secondaryGlowRadius,
                                           std::min(click->secondaryOpacity * .75, .9),
                                           *transform, backingScale);
    if (click->accentSize > 0 && click->accentOpacity > .001 && click->accentOffset > 0) {
        const double footprint = (click->accentOffset + click->accentSize) * 2;
        if (const auto transform = projectedGeometry(patch(footprint), *projection, scaleX, scaleY)) {
            PreviewOverlayLayer layer;
            layer.bounds = QRectF(0, 0, footprint, footprint);
            layer.transform = *transform;
            const double scale = viewScale(*transform) * backingScale;
            const QSize pixels(int(std::ceil(footprint * scale)), int(std::ceil(footprint * scale)));
            auto image = canvas(pixels);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.scale(pixels.width() / footprint, pixels.height() / footprint);
            painter.setPen(Qt::NoPen);
            painter.setBrush(color(appearance.clickColor, click->accentOpacity));
            const double center = footprint / 2, offset = click->accentOffset,
                         size = click->accentSize;
            for (const QPointF dot : {QPointF(center, center - offset), QPointF(center, center + offset),
                                      QPointF(center - offset, center),
                                      QPointF(center + offset, center)})
                painter.drawEllipse(QRectF(dot.x() - size / 2, dot.y() - size / 2, size, size));
            painter.end();
            layer.image = image;
            layer.visible = true;
            overlay.accent = layer;
        }
    }
    return overlay;
}
} // namespace dogsc
