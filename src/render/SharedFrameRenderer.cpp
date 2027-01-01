#include "SharedFrameRenderer.h"
#include "WebView2HtmlRenderer.h"
#include <QFontMetricsF>
#include <QPainter>
#include <cmath>
#include <numbers>
namespace dogsc {
namespace {
QColor color(HexColor value, double alpha = 1) {
    auto c = QColor::fromRgb(QRgb(value.rgb24));
    c.setAlphaF(float(std::clamp(alpha, 0.0, 1.0)));
    return c;
}
QColor rgb(double r, double g, double b, double a = 1) {
    return QColor::fromRgbF(float(r), float(g), float(b), float(a));
}
bool isEmpty(CompositionRect r) {
    return !(r.width > 0) || !(r.height > 0);
}
CompositionRect inset(CompositionRect r, double dx, double dy) {
    return {r.x + dx, r.y + dy, r.width - 2 * dx, r.height - 2 * dy};
}
CompositionRect inset(CompositionRect r, double d) {
    return inset(r, d, d);
}
CompositionRect intersect(CompositionRect a, CompositionRect b) {
    const double x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    const double right = std::min(a.maxX(), b.maxX()), bottom = std::min(a.maxY(), b.maxY());
    if (right <= x || bottom <= y)
        return {};
    return {x, y, right - x, bottom - y};
}
CompositionRect unite(CompositionRect a, CompositionRect b) {
    if (isEmpty(a))
        return b;
    if (isEmpty(b))
        return a;
    const double x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.maxX(), b.maxX()) - x, std::max(a.maxY(), b.maxY()) - y};
}
CompositionRect mapRect(const QTransform &t, CompositionRect r) {
    const auto mapped = t.mapRect(QRectF(r.x, r.y, r.width, r.height));
    return {mapped.x(), mapped.y(), mapped.width(), mapped.height()};
}
CompositionRect translated(CompositionRect r, double dx, double dy) {
    return {r.x + dx, r.y + dy, r.width, r.height};
}
// Rotation about a point in top-left canvas coordinates; positive angles turn
// clockwise on screen.
QTransform rotation(CompositionPoint center, double radians) {
    return QTransform::fromTranslate(-center.x, -center.y) * QTransform().rotateRadians(radians) *
           QTransform::fromTranslate(center.x, center.y);
}
GpuLayer imageLayer(const GpuImage &image, double opacity = 1) {
    GpuLayer layer;
    layer.image = image;
    layer.destination = image.area();
    layer.opacity = opacity;
    return layer;
}
GpuLayer fill(QColor c) {
    GpuLayer layer;
    layer.unbounded = true;
    layer.color = c;
    return layer;
}
bool contains(CompositionRect r, double x, double y) {
    return x >= r.x && x < r.maxX() && y >= r.y && y < r.maxY();
}
CompositionRect normalizedIn(CompositionRect r, QSizeF size) {
    return {r.x / size.width(), r.y / size.height(), r.width / size.width(),
            r.height / size.height()};
}
QSize pixelsFor(CompositionRect r) {
    return {std::clamp(int(std::ceil(r.width)), 1, 16384),
            std::clamp(int(std::ceil(r.height)), 1, 16384)};
}
template <typename Cache>
void evict(Cache &cache, qint64 &cost, int countLimit, qint64 costLimit, qint64 incoming) {
    while (!cache.isEmpty() && (cache.size() >= countLimit || cost + incoming > costLimit)) {
        auto oldest = cache.begin();
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        cost -= oldest->bytes;
        cache.erase(oldest);
    }
}
} // namespace

SharedFrameRenderer::SharedFrameRenderer(D3D11ImagePipeline &gpu) : m_gpu(gpu), m_background(gpu) {}

void SharedFrameRenderer::resetCaches() {
    m_masks.clear();
    m_texts.clear();
    m_lastHtmlByClip.clear();
    m_maskCost = m_textCost = 0;
    m_background.resetCache();
}

QSize SharedFrameRenderer::canvasPixels(QSizeF canvas) {
    return {std::max(qRound(std::max(canvas.width(), 2.0)), 2),
            std::max(qRound(std::max(canvas.height(), 2.0)), 2)};
}

bool SharedFrameRenderer::isIdentityProjection(const FrameScreenScene &scene, double tolerance) {
    const auto r = scene.projectionRect();
    if (!(r.width > 0) || !(r.height > 0))
        return true;
    const auto &q = scene.projectedQuad;
    for (const auto &p : q.corners())
        if (!std::isfinite(p.x) || !std::isfinite(p.y))
            return true;
    auto matches = [&](CompositionPoint a, double x, double y) {
        return std::abs(a.x - x) <= tolerance && std::abs(a.y - y) <= tolerance;
    };
    return matches(q.topLeft, r.x, r.y) && matches(q.topRight, r.maxX(), r.y) &&
           matches(q.bottomRight, r.maxX(), r.maxY()) && matches(q.bottomLeft, r.x, r.maxY());
}

CompositionRect SharedFrameRenderer::sourceCropRect(QSizeF size, NormalizedCrop crop) {
    const auto c = crop.clamped();
    return intersect({size.width() * c.x, size.height() * c.y, size.width() * c.width,
                      size.height() * c.height},
                     {0, 0, size.width(), size.height()});
}

std::optional<CompositionRect>
SharedFrameRenderer::cameraSourceCropRect(QSizeF size, const CameraContentFillLayout &layout) {
    const auto declared = layout.source, visible = layout.visibleSource;
    if (!std::isfinite(size.width()) || !std::isfinite(size.height()) || size.width() <= 0 ||
        size.height() <= 0 || !std::isfinite(declared.width) || !std::isfinite(declared.height) ||
        declared.width <= 0 || declared.height <= 0)
        return std::nullopt;
    const double x = (visible.x - declared.x) / declared.width,
                 y = (visible.y - declared.y) / declared.height,
                 width = visible.width / declared.width, height = visible.height / declared.height;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height) ||
        width <= 0 || height <= 0)
        return std::nullopt;
    const auto crop =
        intersect({size.width() * x, size.height() * y, size.width() * width, size.height() * height},
                  {0, 0, size.width(), size.height()});
    if (isEmpty(crop))
        return std::nullopt;
    return crop;
}

// MARK: - Masks and text

GpuMask SharedFrameRenderer::boxMask(CompositionRect rect) const {
    GpuMask mask;
    mask.rect = rect;
    return mask;
}

GpuMask SharedFrameRenderer::roundedMask(CompositionRect rect, double radius) {
    if (isEmpty(rect) || !(radius > 0))
        return boxMask(rect);
    const QSizeF size(rect.width, rect.height);
    const auto key = ContinuousCornerMask::cacheKey(size, radius);
    auto found = m_masks.find(key);
    if (found == m_masks.end()) {
        const auto raster = ContinuousCornerMask::rasterize(size, radius);
        if (raster.coverage.isNull())
            return boxMask(rect);
        CachedTexture entry{m_gpu.uploadMask(raster.coverage), raster.width, raster.height,
                            raster.cap, raster.cost(), 0};
        evict(m_masks, m_maskCost, 48, 64 * 1024 * 1024, entry.bytes);
        m_maskCost += entry.bytes;
        found = m_masks.insert(key, entry);
    }
    found->used = ++m_tick;
    GpuMask mask;
    mask.atlas = found->image;
    mask.rect = rect;
    mask.width = found->width;
    mask.height = found->height;
    mask.cap = found->cap;
    return mask;
}

std::optional<SharedFrameRenderer::TextImage>
SharedFrameRenderer::textImage(const QString &text, HexColor glyph, double fontSize, bool medium) {
    if (text.isEmpty() || !(fontSize > 0))
        return std::nullopt;
    const auto key = QStringLiteral("%1|%2|%3|%4")
                         .arg(text)
                         .arg(fontSize, 0, 'f', 2)
                         .arg(glyph.rgb24)
                         .arg(medium ? 1 : 0);
    auto found = m_texts.find(key);
    if (found == m_texts.end()) {
        // The system UI face at 72 dpi, so one point is one canvas unit.
        QFont font(QStringList{QStringLiteral("Segoe UI"), QStringLiteral("Microsoft YaHei UI")});
        font.setPointSizeF(fontSize);
        font.setWeight(medium ? QFont::Medium : QFont::Normal);
        QImage probe(1, 1, QImage::Format_ARGB32_Premultiplied);
        probe.setDotsPerMeterX(2835);
        probe.setDotsPerMeterY(2835);
        const QFontMetricsF metrics(font, &probe);
        const double width = metrics.horizontalAdvance(text);
        const auto glyphs = metrics.tightBoundingRect(text);
        const auto bounds =
            glyphs.united(QRectF(0, -metrics.ascent(), width, metrics.ascent() + metrics.descent()))
                .toAlignedRect();
        if (bounds.width() <= 0 || bounds.height() <= 0 || bounds.width() >= 32768)
            return std::nullopt;
        QImage raster(bounds.width() + 2, bounds.height() + 2, QImage::Format_ARGB32_Premultiplied);
        raster.setDotsPerMeterX(2835);
        raster.setDotsPerMeterY(2835);
        raster.fill(Qt::transparent);
        {
            QPainter painter(&raster);
            painter.setRenderHint(QPainter::TextAntialiasing);
            painter.setFont(font);
            painter.setPen(color(glyph, .86));
            painter.drawText(QPointF(1 - bounds.x(), 1 - bounds.y()), text);
        }
        CachedTexture entry{m_gpu.upload(raster), raster.width(), raster.height(), 0,
                            qint64(raster.width()) * raster.height() * 4, 0};
        evict(m_texts, m_textCost, 96, 12 * 1024 * 1024, entry.bytes);
        m_textCost += entry.bytes;
        found = m_texts.insert(key, entry);
    }
    found->used = ++m_tick;
    return TextImage{found->image, QSizeF(found->width, found->height)};
}

// MARK: - Frame

GpuImage SharedFrameRenderer::backgroundImage(const FrameBackgroundScene &scene, QSize canvas,
                                              const GpuImage *wallpaper, double time) {
    std::optional<GpuImage> source;
    if (wallpaper && wallpaper->isValid())
        source = *wallpaper;
    return m_background.render(scene, canvas, source, time);
}

GpuImage SharedFrameRenderer::composite(const FrameRenderPlan &plan,
                                        const SharedFrameRenderResources &resources) {
    return render(plan.scene, resources);
}

GpuImage SharedFrameRenderer::render(const FrameScene &scene,
                                     const SharedFrameRenderResources &resources,
                                     const GpuImage *over) {
    const QSize pixels = canvasPixels(scene.canvasSize);
    const CompositionRect canvas{0, 0, double(pixels.width()), double(pixels.height())};
    const GpuImage *base = over && over->isValid() ? over
                           : resources.preparedBackground && resources.preparedBackground->isValid()
                               ? &*resources.preparedBackground
                               : nullptr;
    GpuImage result;
    if (base) {
        result = m_gpu.resample(*base, pixels, canvas);
    } else {
        const auto lowered = backgroundImage(
            scene.background, pixels, resources.wallpaper ? &*resources.wallpaper : nullptr,
            scene.time);
        // `backgroundImage` always allocates a fresh per-frame surface; reuse it directly when
        // it already matches the output canvas to avoid an extra full-canvas GPU copy pass.
        if (lowered.isValid() && lowered.size == pixels && lowered.extent == canvas &&
            lowered.premultiplied) {
            result = lowered;
        } else {
            result = m_gpu.resample(lowered, pixels, canvas);
        }
    }

    const bool hasAttachedCursor = scene.layerOrder.contains(FrameLayerRole::cursor) &&
                                   scene.cursor &&
                                   scene.cursor->attachment == FrameCursorAttachment::screen &&
                                   resources.cursor && resources.cursor->isValid();
    const bool projectsScreen = !isIdentityProjection(scene.screen);
    const double screenSuppression = scene.stickerBackdrop.screenSuppression;
    const double cameraSuppression = scene.stickerBackdrop.cameraSuppression;
    const double screenVisibility =
        (1 - std::clamp(screenSuppression, 0.0, 1.0)) * scene.screen.opacity;
    const double cameraVisibility = 1 - std::clamp(cameraSuppression, 0.0, 1.0);

    std::optional<GpuImage> compositeBeforeCamera, visibleCameraLayer;
    for (const auto role : scene.layerOrder) {
        switch (role) {
        case FrameLayerRole::background:
            break;
        case FrameLayerRole::screen:
            if (screenVisibility <= .001)
                continue;
            if (!renderScreen(result, scene, resources, projectsScreen && hasAttachedCursor,
                              screenVisibility))
                return result;
            break;
        case FrameLayerRole::cursor: {
            // A projected screen owns its cursor so both share one homography.
            if (projectsScreen && hasAttachedCursor)
                continue;
            if (screenVisibility <= .001 || !scene.cursor || !resources.cursor ||
                !resources.cursor->isValid())
                continue;
            const auto layer = cursorLayer(QSizeF(resources.cursor->size), *scene.cursor);
            if (!layer)
                continue;
            if (screenVisibility >= .999) {
                drawCursor(result, *layer, *resources.cursor, {});
            } else {
                auto group = m_gpu.frameSurface(pixels, canvas);
                drawCursor(group, *layer, *resources.cursor, {});
                m_gpu.draw(result, imageLayer(group, screenVisibility));
            }
            break;
        }
        case FrameLayerRole::spotlight:
            if (screenVisibility <= .001 || !resources.screen.isValid())
                continue;
            applyingFocusEffect(result, scene, resources.screen);
            applyingSpotlights(result, scene, resources.screen);
            break;
        case FrameLayerRole::camera: {
            compositeBeforeCamera = result;
            visibleCameraLayer.reset();
            if (cameraVisibility <= .001)
                continue;
            if (!scene.camera || scene.camera->opacity <= 0 || !resources.camera ||
                !resources.camera->isValid())
                continue;
            const auto layer = renderCamera(*scene.camera, *resources.camera, pixels,
                                            cameraVisibility, resources.cameraFaceRegions,
                                            resources.cameraContentCrop);
            if (!layer.isValid())
                continue;
            visibleCameraLayer = layer;
            // The pre-camera composite stays intact for a sticker backdrop.
            result = m_gpu.resample(result, pixels, canvas);
            m_gpu.draw(result, imageLayer(layer));
            break;
        }
        case FrameLayerRole::stickers: {
            if (scene.stickers.isEmpty() && scene.videoOverlays.isEmpty() &&
                scene.animations.isEmpty())
                continue;
            // A sticker normally softens the canvas/screen composite but leaves
            // the independently-authored camera crisp; only clips that opt in
            // soften the camera. "Hide screen" means the authored background
            // is the backdrop, so the screen blur eases away with suppression.
            const double baseBlur =
                scene.stickerBackdrop.screenBlur * (1 - std::clamp(screenSuppression, 0.0, 1.0));
            const double cameraBlur = scene.stickerBackdrop.cameraBlur;
            GpuImage backdrop = compositeBeforeCamera.value_or(result);
            if (baseBlur > .01)
                backdrop = m_gpu.blur(backdrop, baseBlur, true);
            GpuImage stage = m_gpu.resample(backdrop, pixels, canvas);
            auto renderOverlayPass = [&](bool aboveCameraPass) {
                for (const auto &vo : scene.videoOverlays) {
                    if (vo.aboveCamera != aboveCameraPass)
                        continue;
                    auto source = resources.videoOverlays.value(vo.id);
                    if (!source.isValid())
                        continue;
                    if (vo.mediaRotation && !vo.mediaRotation->isIdentity()) {
                        const QSizeF sz(source.size);
                        const double aspect = sz.width() / std::max(sz.height(), 1.0);
                        const MediaRotation::Transform t(*vo.mediaRotation, aspect);
                        const int outW = std::max(2, int(std::lround(t.swapsAxes ? sz.height() : sz.width())));
                        const int outH = std::max(2, int(std::lround(t.swapsAxes ? sz.width() : sz.height())));
                        auto rotated = m_gpu.frameSurface(QSize(outW, outH), {0, 0, double(outW), double(outH)});
                        const double cx = outW * 0.5, cy = outH * 0.5;
                        const double det = std::max(t.cosine * t.cosine + t.sine * t.sine, 1e-12);
                        const QTransform inv = QTransform::fromTranslate(-cx, -cy) *
                                               QTransform(t.cosine / det, -t.sine / det,
                                                          t.sine / det, t.cosine / det, 0, 0) *
                                               QTransform::fromTranslate(cx, cy);
                        GpuLayer rotLayer = imageLayer(source);
                        rotLayer.destination = {cx - sz.width() * 0.5, cy - sz.height() * 0.5,
                                                sz.width(), sz.height()};
                        rotLayer.canvasToLayer = inv;
                        m_gpu.draw(rotated, rotLayer);
                        source = rotated;
                    }
                    FrameStickerScene card;
                    card.id = vo.id;
                    card.position = vo.position;
                    card.width = vo.width;
                    card.rotationRadians = vo.rotationRadians;
                    card.opacity = vo.opacity;
                    card.scale = 1.0;
                    card.cornerRadius = vo.cornerRadius;
                    card.shadowOpacity = 0.22;
                    card.shadowRadius = 22.0;
                    card.shadowOffset = {0, 10};
                    card.aboveCamera = vo.aboveCamera;
                    renderSticker(stage, source, card, canvas);
                }
                for (const auto &sticker : scene.stickers) {
                    if (sticker.aboveCamera != aboveCameraPass)
                        continue;
                    const auto source = resources.stickers.value(sticker.relativePath);
                    if (!source.isValid())
                        continue;
                    renderSticker(stage, source, sticker, canvas);
                }
                for (const auto &anim : scene.animations) {
                    if (anim.aboveCamera != aboveCameraPass)
                        continue;
                    renderAnimation(stage, anim, canvas, resources.allowBlockingHtmlRender);
                }
            };
            // Overlays marked below-camera render before the camera layer.
            renderOverlayPass(false);
            if (visibleCameraLayer) {
                auto cameraLayer = *visibleCameraLayer;
                if (cameraBlur > .01)
                    cameraLayer = m_gpu.blur(cameraLayer, cameraBlur, true);
                m_gpu.draw(stage, imageLayer(cameraLayer));
            }
            // Overlays marked above-camera render over the camera layer.
            renderOverlayPass(true);
            result = stage;
            break;
        }
        case FrameLayerRole::subtitles: {
            if (scene.transitionFadeBlack > .001)
                m_gpu.draw(result,
                           fill(QColor::fromRgbF(0, 0, 0,
                                                 float(std::clamp(scene.transitionFadeBlack, 0.0,
                                                                  1.0)))));
            double stackOffset = 0.0;
            for (const auto &sub : scene.subtitles) {
                renderSubtitle(result, sub, canvas, stackOffset);
                stackOffset += canvas.height * sub.style.fontScale * 1.9;
            }
            break;
        }
        }
    }
    if (scene.keyboardHint) {
        const bool hasBottomSub = std::any_of(
            scene.subtitles.cbegin(), scene.subtitles.cend(), [](const FrameSubtitleScene &s) {
                return s.opacity > .01 && s.style.position == SubtitlePosition::bottom;
            });
        renderKeyboardHint(result, *scene.keyboardHint, canvas, hasBottomSub);
    }
    if (scene.transitionFadeBlack > .001 && !scene.layerOrder.contains(FrameLayerRole::subtitles)) {
        m_gpu.draw(result,
                   fill(QColor::fromRgbF(0, 0, 0,
                                         float(std::clamp(scene.transitionFadeBlack, 0.0, 1.0)))));
    }
    return result;
}

// MARK: - Screen

GpuImage SharedFrameRenderer::applyingMosaics(const QVector<FrameMosaicScene> &mosaics,
                                              const GpuImage &source) {
    GpuImage result = source;
    const auto extent = source.area();
    for (const auto &mosaic : mosaics) {
        if (mosaic.style != MosaicEffectStyle::blur)
            continue;
        const double progress = mosaic.transitionProgress;
        if (progress <= .001)
            continue;
        const auto r = mosaic.sourceRect.clamped();
        const auto rect = intersect({extent.x + extent.width * r.x, extent.y + extent.height * r.y,
                                     extent.width * r.width, extent.height * r.height},
                                    extent);
        if (rect.width <= 1 || rect.height <= 1)
            continue;
        const double radius = (4 + mosaic.intensity * 44) * progress;
        // A local softening box does not need a full-frame Gaussian pass.
        const auto sample = intersect(inset(rect, -radius * 3), extent);
        auto region = m_gpu.frameSurface(pixelsFor(sample), sample);
        auto copy = imageLayer(result);
        m_gpu.draw(region, copy, D3D11ImagePipeline::Blend::replace);
        const auto blurred = m_gpu.blur(region, radius, true);
        GpuLayer layer = imageLayer(blurred);
        layer.mask = roundedMask(rect, std::min(rect.width, rect.height) * mosaic.cornerRadius);
        result = m_gpu.mix(result, layer);
    }
    return result;
}

bool SharedFrameRenderer::renderScreen(GpuImage &target, const FrameScene &frame,
                                       const SharedFrameRenderResources &resources,
                                       bool attachCursor, double visibility) {
    const auto &scene = frame.screen;
    if (!resources.screen.isValid())
        return false;
    GpuImage screenBase = resources.screen;
    if (scene.beauty.isEnabled())
        screenBase = m_gpu.applyCameraBeauty(screenBase, scene.beauty, resources.cameraFaceRegions);
    if (scene.screenExposure.isActive())
        screenBase = m_gpu.applyScreenExposure(screenBase, scene.screenExposure);
    if (scene.screenLook.isActive() || !scene.pictureColor.isNeutral())
        screenBase = m_gpu.applyScreenOptics(screenBase, scene.screenLook, scene.pictureColor,
                                             scene.opticsFocus, scene.opticsMagnification,
                                             frame.time);
    auto source = applyingMosaics(scene.mosaics, screenBase);
    QSizeF sourceSize(source.size);
    auto crop = sourceCropRect(sourceSize, scene.sourceCrop);
    if (crop.width <= 1 || crop.height <= 1)
        return false;
    if (scene.mediaTransform) {
        const auto &t = *scene.mediaTransform;
        const int outW = std::max(2, int(std::lround(t.swapsAxes ? crop.height : crop.width)));
        const int outH = std::max(2, int(std::lround(t.swapsAxes ? crop.width : crop.height)));
        auto rotated = m_gpu.frameSurface(QSize(outW, outH), {0, 0, double(outW), double(outH)});
        const double cx = outW * 0.5, cy = outH * 0.5;
        const double det = std::max(t.cosine * t.cosine + t.sine * t.sine, 1e-12);
        const QTransform inv = QTransform::fromTranslate(-cx, -cy) *
                               QTransform(t.cosine / det, -t.sine / det,
                                          t.sine / det, t.cosine / det, 0, 0) *
                               QTransform::fromTranslate(cx, cy);
        GpuLayer rotLayer = imageLayer(source);
        rotLayer.destination = {cx - crop.width * 0.5, cy - crop.height * 0.5,
                                crop.width, crop.height};
        rotLayer.normalizedSource = normalizedIn(crop, sourceSize);
        rotLayer.canvasToLayer = inv;
        m_gpu.draw(rotated, rotLayer);
        source = rotated;
        sourceSize = QSizeF(source.size);
        crop = {0, 0, sourceSize.width(), sourceSize.height()};
    }
    const auto baseRect = scene.baseRect, finalRect = scene.finalRect;
    if (isEmpty(baseRect) || isEmpty(finalRect))
        return false;
    const QSize pixels = canvasPixels(frame.canvasSize);
    const CompositionRect canvas{0, 0, double(pixels.width()), double(pixels.height())};
    const double fitScale = std::min(baseRect.width / std::max(crop.width, 1.0),
                                     baseRect.height / std::max(crop.height, 1.0));
    // EXP-001 / PRE-006: map the cropped source straight into the final zoomed
    // rectangle, so every source pixel survives until the output sampling.
    const double finalScale = fitScale * (finalRect.width / baseRect.width);
    const CompositionRect content{finalRect.midX() - crop.width * finalScale / 2,
                                  finalRect.midY() - crop.height * finalScale / 2,
                                  crop.width * finalScale, crop.height * finalScale};
    const auto normalizedCrop = normalizedIn(crop, sourceSize);
    const auto projectionRect = scene.projectionRect();
    const auto &decoration = scene.decoration;
    const double projectionCornerRadius =
        decoration ? decoration->outerCornerRadius : scene.cornerRadius;
    auto contentMask = [&] {
        if (!decoration)
            return roundedMask(finalRect, scene.cornerRadius);
        return decoration->contentCornerRadius > 0
                   ? roundedMask(finalRect, decoration->contentCornerRadius)
                   : boxMask(finalRect);
    };
    auto projectionMask = [&] {
        return decoration ? roundedMask(projectionRect, decoration->outerCornerRadius)
                          : contentMask();
    };
    std::optional<SharedFrameCursorLayer> cursor;
    if (attachCursor && frame.cursor && resources.cursor)
        cursor = cursorLayer(QSizeF(resources.cursor->size), *frame.cursor);

    auto drawBorder = [&](GpuImage &t, const QTransform &toLayer) {
        if (scene.borderWidth <= 0)
            return;
        const auto borderRect = inset(projectionRect, -scene.borderWidth);
        auto layer = fill(color(scene.borderColor, scene.borderOpacity));
        layer.mask = roundedMask(borderRect, projectionCornerRadius + scene.borderWidth);
        layer.canvasToLayer = toLayer;
        m_gpu.draw(t, layer);
    };
    auto contentLayer = [&](const QTransform &toLayer) {
        GpuLayer layer = imageLayer(source);
        layer.destination = content;
        layer.normalizedSource = normalizedCrop;
        layer.canvasToLayer = toLayer;
        return layer;
    };
    // The canonical 2D card: border behind, chrome, clipped pixels, cursor.
    auto decorated = [&](GpuImage &t) {
        drawBorder(t, {});
        if (decoration)
            drawScreenChrome(t, *decoration, {}, {});
        auto layer = contentLayer({});
        layer.mask = contentMask();
        if (decoration)
            layer.mask2 = projectionMask();
        m_gpu.draw(t, layer);
        if (cursor)
            drawCursor(t, *cursor, *resources.cursor, {});
    };
    // Window/device chrome is structural: chrome, pixels, border and cursor
    // are built in the decoded screen's native density, then projected once.
    auto unifiedCard = [&](GpuImage &t, const QTransform &projection) {
        const double scaleX = crop.width / finalRect.width, scaleY = crop.height / finalRect.height;
        if (!std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX <= 0 || scaleY <= 0)
            return false;
        const QTransform canvasToNative(scaleX, 0, 0, scaleY, -finalRect.x * scaleX,
                                        -finalRect.y * scaleY);
        const auto nativeProjection = mapRect(canvasToNative, projectionRect);
        if (isEmpty(nativeProjection))
            return false;
        const double radiusScale = std::max(std::min(scaleX, scaleY), .0001);
        auto footprint = nativeProjection;
        const double nativeBorderWidth = scene.borderWidth * radiusScale;
        const auto nativeBorderRect = inset(nativeProjection, -nativeBorderWidth);
        if (nativeBorderWidth > 0)
            footprint = unite(footprint, nativeBorderRect);
        if (cursor) {
            const auto nativeCursor = mapRect(canvasToNative, cursor->footprint);
            if (!isEmpty(nativeCursor))
                footprint = unite(footprint, nativeCursor);
        }
        if (isEmpty(footprint))
            return false;
        auto card = m_gpu.frameSurface(pixelsFor(footprint), footprint);
        if (nativeBorderWidth > 0) {
            auto border = fill(color(scene.borderColor, scene.borderOpacity));
            border.mask = roundedMask(nativeBorderRect,
                                      projectionCornerRadius * radiusScale + nativeBorderWidth);
            m_gpu.draw(card, border);
        }
        drawScreenChrome(card, *decoration, canvasToNative, {});
        GpuLayer pixelsLayer = imageLayer(source);
        pixelsLayer.destination = {0, 0, crop.width, crop.height};
        pixelsLayer.normalizedSource = normalizedCrop;
        // v0.2.1: preserve screen content rounded corners inside 3D-tilted mockups too.
        pixelsLayer.mask =
            decoration->contentCornerRadius > 0
                ? roundedMask({0, 0, crop.width, crop.height},
                              decoration->contentCornerRadius * radiusScale)
                : boxMask({0, 0, crop.width, crop.height});
        pixelsLayer.mask2 = roundedMask(nativeProjection, projectionCornerRadius * radiusScale);
        m_gpu.draw(card, pixelsLayer);
        if (cursor)
            drawCursor(card, *cursor, *resources.cursor, canvasToNative.inverted());
        GpuLayer placed = imageLayer(card);
        placed.canvasToLayer = projection * canvasToNative;
        m_gpu.draw(t, placed);
        return true;
    };
    const bool identity = isIdentityProjection(scene);
    auto projected = [&](GpuImage &t) {
        if (identity) {
            // Ordinary 2D frames never pass through a perspective sampler.
            decorated(t);
            return;
        }
        const auto projection =
            D3D11ImagePipeline::inverseProjection(scene.projectedQuad, projectionRect);
        if (!projection) {
            // Degenerate authored geometry must never blank a recording.
            decorated(t);
            return;
        }
        if (decoration && unifiedCard(t, *projection))
            return;
        // PRE-006 / EXP-001: recorded pixels travel from their native crop
        // straight to the final quad; masks and vector parts share the mapping.
        drawBorder(t, *projection);
        if (decoration)
            drawScreenChrome(t, *decoration, {}, *projection);
        auto layer = contentLayer(*projection);
        // v0.2.1: clip in canonical finalRect so zoomed/aspect-fitted screens keep
        // rounded corners during 3D perspective motion.
        layer.mask = contentMask();
        if (decoration)
            layer.mask2 = projectionMask();
        m_gpu.draw(t, layer);
        if (cursor)
            drawCursor(t, *cursor, *resources.cursor, *projection);
    };

    const bool group = visibility < .999;
    GpuImage groupSurface;
    if (group)
        groupSurface = m_gpu.frameSurface(pixels, canvas);
    GpuImage &destination = group ? groupSurface : target;
    if (scene.shadow && scene.shadow->opacity > 0) {
        if (identity) {
            auto mask = fill(Qt::white);
            mask.mask = projectionMask();
            drawShadow(destination, *scene.shadow, mask, canvas);
            projected(destination);
        } else {
            // The projected shadow is derived from the post-warp alpha.
            auto layer = m_gpu.frameSurface(pixels, canvas);
            projected(layer);
            drawShadow(destination, *scene.shadow, imageLayer(layer), canvas);
            m_gpu.draw(destination, imageLayer(layer));
        }
    } else {
        projected(destination);
    }
    if (group)
        m_gpu.draw(target, imageLayer(groupSurface, visibility));
    return true;
}

void SharedFrameRenderer::drawShadow(GpuImage &target, const FrameShadow &shadow,
                                     GpuLayer maskLayer, CompositionRect canvas) {
    const double sigma = std::max(shadow.radius, 0.0);
    const auto extent = inset(canvas, -(sigma * 3 + 2));
    auto mask = m_gpu.frameSurface(pixelsFor(extent), extent);
    maskLayer.canvasToLayer =
        QTransform::fromTranslate(-shadow.offset.x, -shadow.offset.y) * maskLayer.canvasToLayer;
    maskLayer.opacity = 1;
    m_gpu.draw(mask, maskLayer);
    const auto blurred = sigma > .01 ? m_gpu.blur(mask, sigma, false) : mask;
    auto layer = fill(color(shadow.color, shadow.opacity));
    layer.canvasMask = blurred;
    layer.clip = canvas;
    m_gpu.draw(target, layer);
}

// Original vector chrome with no bundled third-party artwork, clipped to the
// evaluated outer shape. `coordinateTransform` maps canvas coordinates into
// the layer space addressed by `targetToLayer`.
void SharedFrameRenderer::drawScreenChrome(GpuImage &target, const FrameScreenChromeScene &chrome,
                                           const QTransform &coordinateTransform,
                                           const QTransform &targetToLayer) {
    const double scaleX = std::hypot(coordinateTransform.m11(), coordinateTransform.m12());
    const double scaleY = std::hypot(coordinateTransform.m21(), coordinateTransform.m22());
    const double radiusScale = std::max(std::min(scaleX, scaleY), .0001);
    const auto outerRect = mapRect(coordinateTransform, chrome.outerRect);
    const auto toolbarRect = mapRect(coordinateTransform, chrome.toolbarRect);
    const double outerCornerRadius = chrome.outerCornerRadius * radiusScale;
    const auto outerMask = roundedMask(outerRect, outerCornerRadius);
    auto shape = [&](QColor c, std::optional<GpuMask> mask = std::nullopt) {
        auto layer = fill(c);
        layer.canvasToLayer = targetToLayer;
        layer.mask = outerMask;
        layer.mask2 = mask;
        return layer;
    };
    const bool isDevice = chrome.kind != FrameScreenChromeKind::window &&
                          chrome.kind != FrameScreenChromeKind::browser;
    if (isDevice) {
        // A restrained graphite chassis: continuous metal rim, uniform bezel
        // and no sensor notch drawn over recorded pixels.
        auto metal = shape(Qt::white);
        metal.gradient = GpuGradient{GpuGradient::Kind::linear,
                                     {outerRect.x, outerRect.y},
                                     {outerRect.maxX(), outerRect.maxY()},
                                     0,
                                     0,
                                     rgb(.52, .54, .56),
                                     rgb(.17, .18, .20)};
        m_gpu.draw(target, metal);
        const double shortSide = std::min(outerRect.width, outerRect.height);
        const double rim = std::max(shortSide * .006, .8);
        const auto innerRect = inset(outerRect, rim);
        m_gpu.draw(target, shape(rgb(.055, .06, .065),
                                 roundedMask(innerRect, std::max(outerCornerRadius - rim, 0.0))));
        const double highlightWidth = std::max(shortSide * .006, .8);
        const auto highlightRect = inset(outerRect, highlightWidth * .7);
        auto ring = shape(color(chrome.separatorColor, .42), outerMask);
        ring.cutout =
            roundedMask(highlightRect, std::max(outerCornerRadius - highlightWidth, 0.0));
        m_gpu.draw(target, ring);
        return;
    }
    m_gpu.draw(target, shape(color(chrome.surfaceColor)));
    m_gpu.draw(target, shape(color(chrome.toolbarColor), boxMask(toolbarRect)));
    const double separatorHeight = std::max(toolbarRect.height * .035, .75);
    m_gpu.draw(target, shape(color(chrome.separatorColor),
                             boxMask({toolbarRect.x, toolbarRect.maxY() - separatorHeight,
                                      toolbarRect.width, separatorHeight})));
    const double controlDiameter =
        std::min(std::max(toolbarRect.height * .23, 1.5), toolbarRect.height * .32);
    const double controlMargin = std::max(toolbarRect.height * .31, controlDiameter);
    const double controlSpacing = controlDiameter * 1.62;
    const quint32 controlColors[3]{0xFF5F57, 0xFEBC2E, 0x28C840};
    for (int index = 0; index < 3; ++index) {
        const CompositionRect rect{toolbarRect.x + controlMargin + index * controlSpacing,
                                   toolbarRect.midY() - controlDiameter / 2, controlDiameter,
                                   controlDiameter};
        m_gpu.draw(target, shape(color(HexColor{controlColors[index]}),
                                 roundedMask(rect, controlDiameter / 2)));
    }
    const double controlsEnd =
        toolbarRect.x + controlMargin + controlSpacing * 2 + controlDiameter;
    auto drawText = [&](const QString &text, double fontSize, bool medium, double maximumWidth,
                        CompositionPoint center, CompositionRect clip) {
        if (text.isEmpty() || fontSize <= 0 || maximumWidth <= 2)
            return false;
        const auto image = textImage(text, chrome.glyphColor, fontSize, medium);
        if (!image)
            return false;
        const double scale = std::min(maximumWidth / image->size.width(), 1.0);
        const double width = image->size.width() * scale, height = image->size.height() * scale;
        GpuLayer layer = imageLayer(image->image);
        layer.destination = {center.x - width / 2, center.y - height / 2, width, height};
        layer.canvasToLayer = targetToLayer;
        layer.clip = clip;
        layer.mask = outerMask;
        m_gpu.draw(target, layer);
        return true;
    };
    if (chrome.kind == FrameScreenChromeKind::window) {
        const auto title = chrome.title.trimmed();
        if (!drawText(title, std::max(toolbarRect.height * .30, 5.0), true,
                      std::max(toolbarRect.width * .46, 2.0),
                      {toolbarRect.midX(), toolbarRect.midY()}, toolbarRect)) {
            const double titleWidth =
                std::min(toolbarRect.width * .22, toolbarRect.height * 3.2);
            const double titleHeight = std::max(toolbarRect.height * .11, 1.0);
            const CompositionRect titleRect{toolbarRect.midX() - titleWidth / 2,
                                            toolbarRect.midY() - titleHeight / 2, titleWidth,
                                            titleHeight};
            m_gpu.draw(target, shape(color(chrome.glyphColor, .38),
                                     roundedMask(titleRect, titleHeight / 2)));
        }
        return;
    }
    // Browser: a balanced address field between the controls and the edge.
    const double fieldMargin = std::max(toolbarRect.height * .28, 2.0);
    const double availableMinX = controlsEnd + fieldMargin;
    const double availableMaxX = toolbarRect.maxX() - fieldMargin;
    const double availableWidth = std::max(availableMaxX - availableMinX, 2.0);
    const double fieldHeight = std::max(toolbarRect.height * .44, 2.0);
    const auto address = chrome.browserAddress.trimmed();
    const double fontSize = std::max(fieldHeight * .38, 5.0);
    const auto measured = textImage(address, chrome.glyphColor, fontSize, false);
    const double textWidth = measured ? measured->size.width() : 0;
    const double fieldWidth =
        std::min(std::max(textWidth + fieldHeight * 1.7, fieldHeight * 3), availableWidth);
    const double fieldCenterX = std::min(std::max(toolbarRect.midX(), availableMinX + fieldWidth / 2),
                                         availableMaxX - fieldWidth / 2);
    const CompositionRect fieldRect{fieldCenterX - fieldWidth / 2,
                                    toolbarRect.midY() - fieldHeight / 2, fieldWidth, fieldHeight};
    m_gpu.draw(target,
               shape(color(chrome.fieldColor), roundedMask(fieldRect, fieldHeight / 2)));
    const double glyphDiameter = std::max(fieldHeight * .22, 1.0);
    const CompositionRect glyphRect{fieldRect.x + fieldHeight * .34,
                                    fieldRect.midY() - glyphDiameter / 2, glyphDiameter,
                                    glyphDiameter};
    m_gpu.draw(target, shape(color(chrome.glyphColor, .62),
                             roundedMask(glyphRect, glyphDiameter / 2)));
    drawText(address, fontSize, false, std::max(fieldRect.width - fieldHeight * 1.35, 2.0),
             {fieldRect.midX(), fieldRect.midY()}, fieldRect);
}

// MARK: - Cursor

std::optional<SharedFrameCursorLayer>
SharedFrameRenderer::cursorLayer(QSizeF sourceSize, const FrameCursorScene &scene) {
    if (!(sourceSize.width() > 0) || !(sourceSize.height() > 0))
        return std::nullopt;
    const auto &layout = scene.layout;
    SharedFrameCursorLayer result;
    result.sprite = {layout.origin.x, layout.origin.y, layout.size.width(), layout.size.height()};
    result.pointer = layout.pointer;
    result.rotationRadians = std::abs(scene.rotationRadians) > .0001 ? scene.rotationRadians : 0;
    // The source's counter-clockwise rotation (bottom-left space) turns the
    // sprite anticlockwise on screen.
    result.footprint = mapRect(rotation(result.pointer, -result.rotationRadians), result.sprite);
    if (!scene.isClicking)
        return result;
    const double progress = scene.clickPhase ? scene.clickPhase->progress : .25;
    const auto effective = scene.effectiveClickColor();
    const auto pointer = result.pointer;
    auto circle = [&](double diameter) {
        return CompositionRect{pointer.x - diameter / 2, pointer.y - diameter / 2, diameter,
                               diameter};
    };
    using Shape = SharedFrameCursorLayer::Shape;
    const auto geometry = cursorClickGeometry(scene.clickStyle, progress, layout.clickEffectHeight,
                                              scene.clickOpacity, scene.clickScale);
    if (geometry) {
        if (scene.clickStyle == CursorClickEffectStyle::glow) {
            const auto rect = circle(geometry->primaryDiameter);
            result.clicks.push_back(
                {Shape::Kind::glow, rect, 0, color(effective, geometry->primaryOpacity)});
            result.footprint = unite(result.footprint, rect);
        } else {
            if (geometry->secondaryDiameter > 0 && geometry->secondaryOpacity > .001) {
                const auto rect = circle(geometry->secondaryDiameter);
                result.clicks.push_back({geometry->secondaryIsFilled ? Shape::Kind::fill
                                                                     : Shape::Kind::ring,
                                         rect, geometry->secondaryLineWidth,
                                         color(effective, geometry->secondaryOpacity)});
                result.footprint = unite(result.footprint, rect);
            }
            if (geometry->accentSize > 0 && geometry->accentOpacity > .001 &&
                geometry->accentOffset > 0) {
                const double size = geometry->accentSize, offset = geometry->accentOffset;
                const CompositionPoint positions[4]{{pointer.x, pointer.y + offset},
                                                    {pointer.x, pointer.y - offset},
                                                    {pointer.x - offset, pointer.y},
                                                    {pointer.x + offset, pointer.y}};
                for (const auto &position : positions) {
                    const CompositionRect dot{position.x - size / 2, position.y - size / 2, size,
                                              size};
                    // Each burst dot is composited beneath the accumulated layer.
                    result.clicks.prepend(
                        {Shape::Kind::fill, dot, 0, color(effective, geometry->accentOpacity)});
                    result.footprint = unite(result.footprint, dot);
                }
            }
            if (geometry->primaryDiameter > 0 && geometry->primaryOpacity > .001) {
                const auto rect = circle(geometry->primaryDiameter);
                result.clicks.push_back({geometry->primaryIsFilled ? Shape::Kind::fill
                                                                   : Shape::Kind::ring,
                                         rect, geometry->primaryLineWidth,
                                         color(effective, geometry->primaryOpacity)});
                result.footprint = unite(result.footprint, rect);
            }
        }
    } else {
        const auto rect = circle(layout.clickDiameter * scene.clickScale);
        result.clicks.push_back(
            {Shape::Kind::ring, rect, layout.clickLineWidth, color(effective, scene.clickOpacity)});
        result.footprint = unite(result.footprint, rect);
    }
    return result;
}

void SharedFrameRenderer::drawCursor(GpuImage &target, const SharedFrameCursorLayer &layer,
                                     const GpuImage &sprite, const QTransform &targetToLayer) {
    using Kind = SharedFrameCursorLayer::Shape::Kind;
    for (const auto &shape : layer.clicks) {
        auto click = fill(shape.color);
        click.canvasToLayer = targetToLayer;
        const double radius = shape.rect.width / 2;
        if (shape.kind == Kind::glow) {
            click.gradient = GpuGradient{GpuGradient::Kind::radial,
                                         {shape.rect.midX(), shape.rect.midY()},
                                         {},
                                         0,
                                         radius,
                                         shape.color,
                                         QColor(shape.color.red(), shape.color.green(),
                                                shape.color.blue(), 0)};
            click.color = Qt::white;
            click.clip = shape.rect;
        } else {
            click.mask = roundedMask(shape.rect, radius);
            if (shape.kind == Kind::ring) {
                const auto inner = inset(shape.rect, shape.lineWidth);
                if (!isEmpty(inner))
                    click.cutout = roundedMask(inner, std::max(inner.width / 2, 0.0));
            }
        }
        m_gpu.draw(target, click);
    }
    GpuLayer cursor = imageLayer(sprite);
    cursor.destination = layer.sprite;
    cursor.canvasToLayer = targetToLayer * rotation(layer.pointer, layer.rotationRadians);
    m_gpu.draw(target, cursor);
}

// MARK: - Focus and spotlight

// Spotlight and focus dim the complete base composite: wallpaper, recorded
// pixels, chrome, border, shadow and cursor. Camera and stickers come later.
void SharedFrameRenderer::applyingFocusEffect(GpuImage &result, const FrameScene &frame,
                                              const GpuImage &source) {
    const auto &screen = frame.screen;
    const auto &focus = screen.focusEffect;
    if (!focus || focus->progress <= .001)
        return;
    const QSizeF size(source.size);
    const auto crop = sourceCropRect(size, screen.sourceCrop);
    const auto finalRect = screen.finalRect, baseRect = screen.baseRect;
    if (crop.width <= 1 || crop.height <= 1 || baseRect.width <= 0)
        return;
    const double sourceX = focus->center.x * size.width(), sourceY = focus->center.y * size.height();
    if (!contains(crop, sourceX, sourceY))
        return;
    const double scale = std::min(baseRect.width / crop.width, baseRect.height / crop.height) *
                         finalRect.width / baseRect.width;
    const CompositionRect placed{finalRect.midX() - crop.width * scale / 2,
                                 finalRect.midY() - crop.height * scale / 2, crop.width * scale,
                                 crop.height * scale};
    const QPointF point(placed.x + (sourceX - crop.x) * scale,
                        placed.y + (sourceY - crop.y) * scale);
    const auto &effect = focus->effect;
    const double shortEdge = std::min(placed.width, placed.height);
    const double radius = effect.clearHalfWidth(shortEdge);
    GpuGradient gradient;
    gradient.start = point;
    gradient.color0 = Qt::white;
    gradient.color1 = QColor(255, 255, 255, 0);
    if (effect.shape == FocusEffectShape::linear) {
        // The angle follows the source image's top-left coordinates.
        const double angle = effect.angleDegrees.value_or(0) * std::numbers::pi / 180;
        gradient.kind = GpuGradient::Kind::band;
        gradient.end = QPointF(-std::sin(angle), std::cos(angle));
        gradient.radius0 = radius;
        gradient.radius1 = effect.featherWidth(shortEdge);
    } else {
        gradient.kind = GpuGradient::Kind::radial;
        gradient.radius0 = radius;
        gradient.radius1 = radius + std::max(radius * effect.softness * 1.5, .5);
    }
    const QSize pixels = canvasPixels(frame.canvasSize);
    const CompositionRect canvas{0, 0, double(pixels.width()), double(pixels.height())};
    GpuLayer maskLayer;
    maskLayer.gradient = gradient;
    maskLayer.unbounded = true;
    if (!isIdentityProjection(screen)) {
        const auto projection =
            D3D11ImagePipeline::inverseProjection(screen.projectedQuad, screen.projectionRect());
        if (!projection)
            return;
        maskLayer.canvasToLayer = *projection;
        maskLayer.clip = screen.projectionRect();
    }
    auto mask = m_gpu.frameSurface(pixels, canvas);
    m_gpu.draw(mask, maskLayer);
    // Only the intentionally defocused branch is blurred; feather is coverage
    // between the original pixels and that fixed defocused image.
    const double blurRadius = effect.blur * 28 * std::min(canvas.width, canvas.height) / 1080;
    const auto outside = blurRadius > .01 ? m_gpu.blur(result, blurRadius, true) : result;
    GpuLayer layer = imageLayer(outside);
    layer.destination = canvas;
    layer.canvasMask = mask;
    layer.invertCanvasMask = true;
    layer.dimming = effect.dimming > 0 ? effect.dimming : 0;
    layer.opacity = focus->progress;
    result = m_gpu.mix(result, layer);
}

void SharedFrameRenderer::applyingSpotlights(GpuImage &result, const FrameScene &frame,
                                             const GpuImage &source) {
    const auto &screen = frame.screen;
    QVector<FrameMosaicScene> spotlights;
    for (const auto &m : screen.mosaics)
        if (m.style == MosaicEffectStyle::spotlight && m.transitionProgress > .001)
            spotlights.push_back(m);
    if (spotlights.isEmpty())
        return;
    const QSizeF size(source.size);
    const auto crop = sourceCropRect(size, screen.sourceCrop);
    if (crop.width <= 1 || crop.height <= 1)
        return;
    const auto baseRect = screen.baseRect, finalRect = screen.finalRect;
    if (isEmpty(baseRect) || isEmpty(finalRect))
        return;
    const double finalScale = std::min(baseRect.width / crop.width, baseRect.height / crop.height) *
                              finalRect.width / baseRect.width;
    if (!std::isfinite(finalScale) || finalScale <= 0)
        return;
    const CompositionRect placedCrop{finalRect.midX() - crop.width * finalScale / 2,
                                     finalRect.midY() - crop.height * finalScale / 2,
                                     crop.width * finalScale, crop.height * finalScale};
    const auto &decoration = screen.decoration;
    const auto visibleScreenMask =
        !decoration ? roundedMask(finalRect, screen.cornerRadius)
        : decoration->contentCornerRadius > 0
            ? roundedMask(finalRect, decoration->contentCornerRadius)
            : boxMask(finalRect);
    QTransform projection;
    if (!isIdentityProjection(screen)) {
        const auto mapping =
            D3D11ImagePipeline::inverseProjection(screen.projectedQuad, screen.projectionRect());
        if (!mapping)
            return;
        projection = *mapping;
    }
    const QSize pixels = canvasPixels(frame.canvasSize);
    const CompositionRect canvas{0, 0, double(pixels.width()), double(pixels.height())};
    auto focusMask = m_gpu.frameSurface(pixels, canvas);
    bool hasVisibleFocus = false;
    for (const auto &spotlight : spotlights) {
        const auto r = spotlight.sourceRect.clamped();
        const CompositionRect authored{size.width() * r.x, size.height() * r.y,
                                       size.width() * r.width, size.height() * r.height};
        const auto visible = intersect(authored, crop);
        if (visible.width <= 1 || visible.height <= 1)
            continue;
        const double authoredRadius =
            std::min(authored.width, authored.height) * spotlight.cornerRadius;
        const CompositionRect placed{placedCrop.x + (authored.x - crop.x) * finalScale,
                                     placedCrop.y + (authored.y - crop.y) * finalScale,
                                     authored.width * finalScale, authored.height * finalScale};
        const auto placedVisible =
            intersect(intersect(placed, {placedCrop.x, placedCrop.y, placedCrop.width,
                                         placedCrop.height}),
                      finalRect);
        if (isEmpty(placedVisible))
            continue;
        auto layer = fill(Qt::white);
        layer.mask = roundedMask(placed, authoredRadius * finalScale);
        layer.mask2 = visibleScreenMask;
        layer.clip = placedVisible;
        layer.canvasToLayer = projection;
        m_gpu.draw(focusMask, layer);
        hasVisibleFocus = true;
    }
    if (!hasVisibleFocus)
        return;
    double dimming = 0;
    for (const auto &s : spotlights)
        dimming = std::max(dimming, s.spotlightDimming * s.transitionProgress);
    if (dimming <= .001)
        return;
    // The selected focus stays untouched; only the outside fades darker.
    auto shade = fill(QColor::fromRgbF(0, 0, 0, float(dimming)));
    shade.canvasMask = focusMask;
    shade.invertCanvasMask = true;
    m_gpu.draw(result, shade);
}

// MARK: - Camera and stickers

GpuImage SharedFrameRenderer::renderCamera(const FrameCameraScene &scene, const GpuImage &source,
                                           QSize pixels, double visibility,
                                           const QVector<CameraBeautyFaceRegion> &faceRegions,
                                           const std::optional<NormalizedCrop> &cameraContentCrop) {
    const CompositionRect canvas{0, 0, double(pixels.width()), double(pixels.height())};
    const auto contentRect = scene.rect;
    const auto cameraMask = roundedMask(contentRect, scene.cornerRadius);
    const auto borderOuterRect = inset(contentRect, -scene.borderWidth);
    const auto borderOuterMask =
        scene.borderWidth > 0
            ? roundedMask(borderOuterRect, scene.cornerRadius + scene.borderWidth)
            : cameraMask;
    const QSizeF rawSize(source.size);
    const CompositionRect letterboxCrop =
        cameraContentCrop ? sourceCropRect(rawSize, *cameraContentCrop)
                          : CompositionRect{0, 0, rawSize.width(), rawSize.height()};
    const QSizeF effectiveSize(std::max(letterboxCrop.width, 1.0),
                               std::max(letterboxCrop.height, 1.0));
    const auto contentFill =
        scene.contentFill ? scene.contentFill
                          : cameraContentFill(effectiveSize.width(), effectiveSize.height(),
                                              scene.rect);
    if (!contentFill)
        return {};
    // The track-declared aperture maps onto the actual decoded extent, which
    // may differ after clean-aperture handling or letterbox cropping.
    const auto sourceCrop = cameraSourceCropRect(effectiveSize, *contentFill);
    if (!sourceCrop)
        return {};
    const CompositionRect combinedCrop{letterboxCrop.x + sourceCrop->x,
                                       letterboxCrop.y + sourceCrop->y, sourceCrop->width,
                                       sourceCrop->height};
    auto layer = m_gpu.frameSurface(pixels, canvas);
    if (scene.shadow && scene.shadow->opacity > 0) {
        auto mask = fill(Qt::white);
        mask.mask = borderOuterMask;
        drawShadow(layer, *scene.shadow, mask, canvas);
    }
    if (scene.borderWidth > 0) {
        auto border = fill(color(scene.borderColor));
        border.mask = borderOuterMask;
        border.cutout = cameraMask;
        m_gpu.draw(layer, border);
    }
    GpuImage cameraSource =
        scene.beauty.isEnabled()
            ? m_gpu.applyCameraBeauty(source, scene.beauty, faceRegions)
            : source;
    if (!scene.pictureColor.isNeutral())
        cameraSource = m_gpu.applyScreenOptics(cameraSource, ScreenLook{}, scene.pictureColor);
    GpuLayer placed = imageLayer(cameraSource);
    placed.destination = contentRect;
    placed.normalizedSource = normalizedIn(combinedCrop, rawSize);
    placed.clampsSource = true;
    placed.mirrored = scene.isMirrored;
    placed.mask = cameraMask;
    m_gpu.draw(layer, placed);
    const double opacity = std::clamp(scene.opacity, 0.0, 1.0) * visibility;
    if (opacity >= .999)
        return layer;
    auto faded = m_gpu.frameSurface(pixels, canvas);
    m_gpu.draw(faded, imageLayer(layer, opacity));
    return faded;
}

void SharedFrameRenderer::renderSticker(GpuImage &target, const GpuImage &source,
                                        const FrameStickerScene &scene, CompositionRect canvas) {
    if (scene.opacity <= .001)
        return;
    const QSizeF size(source.size);
    if (size.width() <= 0 || size.height() <= 0)
        return;
    const double width = std::max(canvas.width * scene.width * scene.scale, 2.0);
    const double height = width * size.height() / size.width();
    const CompositionPoint center{canvas.width * (scene.position.x + scene.offset.x),
                                  canvas.height * (scene.position.y + scene.offset.y)};
    const CompositionRect rect{center.x - width / 2, center.y - height / 2, width, height};
    const double cornerRadius =
        std::min(std::max(scene.cornerRadius * width / 1920, 0.0), std::min(width, height) / 2);
    const auto mask = roundedMask(rect, cornerRadius);
    // The card may extend beyond the canvas before its rotation; its border
    // and shadow keep the source's canvas clipping from before the rotation.
    auto bounds = rect;
    double border = 0;
    if (scene.borderWidth > 0) {
        border = std::max(scene.borderWidth * canvas.width / 1920, .5);
        bounds = unite(bounds, intersect(inset(rect, -border), canvas));
    }
    const bool hasShadow = scene.shadowOpacity > .001;
    const double shadowRadius = scene.shadowRadius * canvas.width / 1920;
    const CompositionPoint shadowOffset{scene.shadowOffset.x * canvas.width / 1920,
                                        scene.shadowOffset.y * canvas.width / 1920};
    if (hasShadow)
        bounds = unite(bounds, intersect(inset(translated(rect, shadowOffset.x, shadowOffset.y),
                                               -(shadowRadius * 3 + 2)),
                                         canvas));
    auto card = m_gpu.frameSurface(pixelsFor(bounds), bounds);
    if (hasShadow) {
        auto shadowMask = fill(Qt::white);
        shadowMask.mask = mask;
        drawShadow(card, FrameShadow{HexColor{HexColor::black}, scene.shadowOpacity, shadowRadius,
                                     shadowOffset},
                   shadowMask, canvas);
    }
    if (border > 0) {
        auto ring = fill(color(scene.borderColor));
        ring.mask = roundedMask(inset(rect, -border), cornerRadius + border);
        ring.cutout = mask;
        ring.clip = canvas;
        m_gpu.draw(card, ring);
    }
    GpuLayer image = imageLayer(source);
    image.destination = rect;
    image.mask = mask;
    m_gpu.draw(card, image);
    // Positive angles turn clockwise in the top-left authoring space.
    GpuLayer placed = imageLayer(card, scene.opacity);
    if (std::abs(scene.rotationRadians) > .0001)
        placed.canvasToLayer = rotation(center, -scene.rotationRadians);
    m_gpu.draw(target, placed);
}

void SharedFrameRenderer::renderSubtitle(GpuImage &target, const FrameSubtitleScene &scene,
                                         CompositionRect canvas, double stackOffsetY) {
    if (scene.opacity <= .001 || scene.text.isEmpty() || canvas.width < 16 || canvas.height < 16)
        return;

    QString primaryText = scene.text;
    if (scene.style.entrance == SubtitleEntrance::typewriter && scene.progress < .999) {
        const qsizetype keep = std::clamp(
            qsizetype(std::ceil(primaryText.size() * scene.progress)), qsizetype(1),
            primaryText.size());
        primaryText = primaryText.left(keep);
    }
    const QString secondaryText =
        scene.style.showsSecondary ? scene.secondaryText.value_or(QString{}).trimmed() : QString{};

    const double fontSize = std::clamp(canvas.height * scene.style.fontScale, 12.0, 160.0);
    const double maxTextWidth = std::max(canvas.width * 0.84, 80.0);
    const double strokePx = std::clamp(scene.style.strokeWidth * canvas.height / 1080.0, 0.0, 10.0);
    const double bgOpacity = std::clamp(scene.style.backgroundOpacity, 0.0, 1.0);

    const QString key =
        QStringLiteral("sub|%1|%2|%3|%4|%5|%6|%7|%8|%9|%10|%11")
            .arg(primaryText, secondaryText)
            .arg(fontSize, 0, 'f', 1)
            .arg(int(scene.style.font))
            .arg(scene.style.bold ? 1 : 0)
            .arg(scene.style.textColor.rgb24)
            .arg(scene.style.backgroundColor.rgb24)
            .arg(bgOpacity, 0, 'f', 2)
            .arg(scene.style.strokeColor.rgb24)
            .arg(strokePx, 0, 'f', 1)
            .arg(int(std::lround(maxTextWidth)));

    auto found = m_texts.find(key);
    if (found == m_texts.end()) {
        QStringList families;
        switch (scene.style.font) {
        case SubtitleFont::system:
            families = {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Segoe UI")};
            break;
        case SubtitleFont::rounded:
            families = {QStringLiteral("YouYuan"), QStringLiteral("Microsoft YaHei UI"),
                        QStringLiteral("Segoe UI")};
            break;
        case SubtitleFont::serif:
            families = {QStringLiteral("SimSun"), QStringLiteral("Georgia"),
                        QStringLiteral("Microsoft YaHei UI")};
            break;
        case SubtitleFont::mono:
            families = {QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")};
            break;
        }
        QFont font(families);
        font.setPointSizeF(fontSize);
        font.setWeight(scene.style.bold ? QFont::Bold : QFont::Medium);

        QFont secFont = font;
        secFont.setPointSizeF(std::max(fontSize * 0.76, 10.0));
        secFont.setWeight(QFont::Medium);

        QImage probe(1, 1, QImage::Format_ARGB32_Premultiplied);
        probe.setDotsPerMeterX(2835);
        probe.setDotsPerMeterY(2835);
        const QFontMetricsF metrics(font, &probe);
        const QRectF primBounds =
            metrics.boundingRect(QRectF(0, 0, maxTextWidth, 10000),
                                 Qt::AlignHCenter | Qt::TextWordWrap, primaryText);
        QRectF secBounds;
        double secGap = 0.0;
        if (!secondaryText.isEmpty()) {
            const QFontMetricsF secMetrics(secFont, &probe);
            secBounds = secMetrics.boundingRect(QRectF(0, 0, maxTextWidth, 10000),
                                                Qt::AlignHCenter | Qt::TextWordWrap, secondaryText);
            secGap = fontSize * 0.20;
        }

        const double contentW =
            std::min(std::max(primBounds.width(), secBounds.width()) + 4.0, maxTextWidth);
        const double contentH = primBounds.height() + secGap + secBounds.height();
        const double padX = fontSize * 0.56 + strokePx;
        const double padY = fontSize * 0.28 + strokePx;
        const double shadowPad = bgOpacity < 0.15 ? std::max(fontSize * 0.12, 3.0) : 2.0;
        const int imgW = std::clamp(int(std::ceil(contentW + padX * 2 + shadowPad * 2)), 4, 8192);
        const int imgH = std::clamp(int(std::ceil(contentH + padY * 2 + shadowPad * 2)), 4, 4096);

        QImage raster(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
        raster.setDotsPerMeterX(2835);
        raster.setDotsPerMeterY(2835);
        raster.fill(Qt::transparent);
        {
            QPainter painter(&raster);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::TextAntialiasing, true);

            const QRectF pillRect(shadowPad, shadowPad, imgW - shadowPad * 2.0,
                                  imgH - shadowPad * 2.0);
            if (bgOpacity > 0.01) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(color(scene.style.backgroundColor, bgOpacity));
                const double rad = std::min(fontSize * 0.28, pillRect.height() * 0.45);
                painter.drawRoundedRect(pillRect, rad, rad);
            }

            const QRectF primRect(pillRect.x() + padX, pillRect.y() + padY,
                                  pillRect.width() - padX * 2.0, primBounds.height() + 4.0);
            const QRectF secRect(pillRect.x() + padX,
                                 primRect.y() + primBounds.height() + secGap,
                                 pillRect.width() - padX * 2.0, secBounds.height() + 4.0);

            auto drawOutlinedText = [&](const QFont &f, const QRectF &r, const QString &txt,
                                        double alpha) {
                painter.setFont(f);
                const int flags = Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap;
                if (bgOpacity < 0.25 && strokePx <= 0.1) {
                    const double sh = std::max(fontSize * 0.06, 1.5);
                    painter.setPen(QColor(0, 0, 0, int(190 * alpha)));
                    painter.drawText(r.translated(0, sh), flags, txt);
                }
                if (strokePx > 0.1) {
                    painter.setPen(color(scene.style.strokeColor, alpha));
                    constexpr int kDirs = 8;
                    for (int i = 0; i < kDirs; ++i) {
                        const double a = (2.0 * std::numbers::pi * i) / kDirs;
                        painter.drawText(
                            r.translated(std::cos(a) * strokePx, std::sin(a) * strokePx), flags,
                            txt);
                    }
                }
                painter.setPen(color(scene.style.textColor, alpha));
                painter.drawText(r, flags, txt);
            };

            drawOutlinedText(font, primRect, primaryText, 1.0);
            if (!secondaryText.isEmpty())
                drawOutlinedText(secFont, secRect, secondaryText, 0.86);
        }

        CachedTexture entry{m_gpu.upload(raster), raster.width(), raster.height(), 0,
                            qint64(raster.width()) * raster.height() * 4, 0};
        evict(m_texts, m_textCost, 96, 16 * 1024 * 1024, entry.bytes);
        m_textCost += entry.bytes;
        found = m_texts.insert(key, entry);
    }
    found->used = ++m_tick;

    const double scale = std::clamp(scene.scale, 0.2, 2.0);
    const double w = found->width * scale;
    const double h = found->height * scale;
    const double x = canvas.x + (canvas.width - w) * 0.5;
    double y = 0.0;
    const double margin = canvas.height * std::clamp(scene.style.bottomMargin, 0.01, 0.45);
    switch (scene.style.position) {
    case SubtitlePosition::bottom:
        y = canvas.y + canvas.height - margin - h - stackOffsetY + scene.offsetY;
        break;
    case SubtitlePosition::center:
        y = canvas.y + (canvas.height - h) * 0.5 - stackOffsetY + scene.offsetY;
        break;
    case SubtitlePosition::top:
        y = canvas.y + margin + stackOffsetY + scene.offsetY;
        break;
    }
    GpuLayer layer = imageLayer(found->image, scene.opacity);
    layer.destination = {x, y, w, h};
    m_gpu.draw(target, layer);
}

void SharedFrameRenderer::renderAnimation(GpuImage &target, const FrameAnimationScene &anim,
                                          CompositionRect canvas, bool allowBlockingHtmlRender) {
    if (anim.opacity <= .001 || canvas.width < 16 || canvas.height < 16)
        return;
    const double cardW = std::clamp(canvas.width * anim.width, 64.0, canvas.width * 1.2);
    double aspect = 0.24; // height / width
    switch (anim.templateKind) {
    case AnimationTemplate::lowerThird: aspect = 0.24; break;
    case AnimationTemplate::headline: aspect = 0.30; break;
    case AnimationTemplate::calloutBadge: aspect = 0.22; break;
    case AnimationTemplate::stepCounter: aspect = 0.26; break;
    case AnimationTemplate::quoteCard: aspect = 0.34; break;
    case AnimationTemplate::customHtml: aspect = 0.34; break;
    }
    const double cardH = std::max(cardW * aspect, 44.0);
    const int imgW = std::clamp(int(std::ceil(cardW)), 32, 4096);
    const int imgH = std::clamp(int(std::ceil(cardH)), 24, 2048);

    if (anim.templateKind == AnimationTemplate::customHtml) {
        const QString effectiveHtml =
            anim.htmlSource.trimmed().isEmpty()
                ? WebView2HtmlRenderer::defaultSampleHtml(anim.title, anim.subtitle)
                : anim.htmlSource;
        const int qTime = int(std::lround(std::max(anim.localTime, 0.0) * 30.0));
        const QString htmlKey = QStringLiteral("htmlanim|%1|%2|%3|%4")
                                    .arg(qHash(effectiveHtml))
                                    .arg(imgW)
                                    .arg(imgH)
                                    .arg(qTime);
        const QString clipKey = !anim.id.isEmpty()
                                    ? anim.id
                                    : QStringLiteral("htmlclip|%1").arg(qHash(effectiveHtml));
        auto foundHtml = m_texts.find(htmlKey);
        GpuImage htmlImage;
        double w = double(imgW);
        double h = double(imgH);
        if (foundHtml != m_texts.end()) {
            foundHtml->used = ++m_tick;
            htmlImage = foundHtml->image;
            w = foundHtml->width;
            h = foundHtml->height;
            m_lastHtmlByClip.insert(clipKey, *foundHtml);
        } else {
            QImage raster;
            if (allowBlockingHtmlRender) {
                raster = WebView2HtmlRenderer::shared().render(
                    effectiveHtml, imgW, imgH, anim.localTime, anim.enterProgress,
                    std::max(anim.duration, 0.1));
            } else {
                raster = WebView2HtmlRenderer::shared().tryGetCached(effectiveHtml, imgW, imgH,
                                                                     anim.localTime);
                if (raster.isNull()) {
                    WebView2HtmlRenderer::shared().warmAsync(
                        effectiveHtml, imgW, imgH, anim.localTime, anim.enterProgress,
                        std::max(anim.duration, 0.1));
                }
            }
            if (!raster.isNull()) {
                CachedTexture entry{m_gpu.upload(raster), raster.width(), raster.height(), 0,
                                    qint64(raster.width()) * raster.height() * 4, ++m_tick};
                evict(m_texts, m_textCost, 96, 24 * 1024 * 1024, entry.bytes);
                m_textCost += entry.bytes;
                foundHtml = m_texts.insert(htmlKey, entry);
                htmlImage = foundHtml->image;
                w = foundHtml->width;
                h = foundHtml->height;
                m_lastHtmlByClip.insert(clipKey, entry);
            } else if (!allowBlockingHtmlRender && m_lastHtmlByClip.contains(clipKey)) {
                const auto &prev = m_lastHtmlByClip[clipKey];
                htmlImage = prev.image;
                w = prev.width;
                h = prev.height;
            } else {
                // Transient fallback card: intentionally NOT cached in m_texts so re-entering
                // the animation clip or recovering WebView2 immediately renders the real frame.
                QImage fallback(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
                fallback.fill(Qt::transparent);
                QPainter p(&fallback);
                p.setRenderHint(QPainter::Antialiasing, true);
                const QRectF bounds(2.0, 2.0, imgW - 4.0, imgH - 4.0);
                p.setPen(QPen(QColor(0xF5, 0x9E, 0x0B, 220), 2.0));
                p.setBrush(QColor(0x11, 0x18, 0x27, 230));
                p.drawRoundedRect(bounds, 14.0, 14.0);
                QFont f(QStringLiteral("Microsoft YaHei UI"));
                f.setPointSizeF(std::clamp(bounds.height() * 0.17, 11.0, 26.0));
                f.setWeight(QFont::DemiBold);
                p.setFont(f);
                p.setPen(QColor(0xFD, 0xE6, 0x8A));
                p.drawText(bounds.adjusted(14, 10, -14, -10), Qt::AlignCenter | Qt::TextWordWrap,
                           WebView2HtmlRenderer::isRuntimeAvailable()
                               ? QStringLiteral("HTML 动效渲染中…")
                               : QStringLiteral("需安装 Microsoft Edge WebView2 Runtime 以渲染自定义 HTML 动效"));
                htmlImage = m_gpu.upload(fallback);
                w = fallback.width();
                h = fallback.height();
            }
        }
        const CompositionPoint center{canvas.x + canvas.width * anim.position.x,
                                      canvas.y + canvas.height * anim.position.y};
        GpuLayer placed = imageLayer(htmlImage, anim.opacity);
        placed.destination = {center.x - w * 0.5, center.y - h * 0.5, w, h};
        if (std::abs(anim.rotationRadians) > .0001)
            placed.canvasToLayer = rotation(center, -anim.rotationRadians);
        m_gpu.draw(target, placed);
        return;
    }
    // Quantize animation progress to 60 steps so static hold frames hit the GPU texture cache 100%.
    const int qEnter = int(std::lround(std::clamp(anim.enterProgress, 0.0, 1.0) * 60.0));
    const int qPulse = anim.templateKind == AnimationTemplate::calloutBadge
                           ? int(std::lround((0.5 + 0.5 * std::sin(anim.localTime * 5.0)) * 20.0))
                           : 0;
    const QString key = QStringLiteral("anim|%1|%2|%3|%4|%5|%6|%7|%8|%9|%10|%11|%12")
                            .arg(int(anim.templateKind))
                            .arg(anim.title, anim.subtitle, anim.badgeText)
                            .arg(imgW)
                            .arg(imgH)
                            .arg(anim.accentColor.rgb24)
                            .arg(anim.backgroundColor.rgb24)
                            .arg(anim.textColor.rgb24)
                            .arg(anim.backgroundOpacity, 0, 'f', 2)
                            .arg(qEnter)
                            .arg(qPulse);

    auto found = m_texts.find(key);
    if (found == m_texts.end()) {
        QImage raster(imgW, imgH, QImage::Format_ARGB32_Premultiplied);
        raster.setDotsPerMeterX(2835);
        raster.setDotsPerMeterY(2835);
        raster.fill(Qt::transparent);
        {
            QPainter p(&raster);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);

            const double enter = double(qEnter) / 60.0;
            const QColor accent = color(anim.accentColor, 1.0);
            const QColor bg = color(anim.backgroundColor, anim.backgroundOpacity);
            const QColor fg = color(anim.textColor, 1.0);
            const QColor subFg = color(anim.textColor, 0.76);
            const QRectF bounds(2.0, 2.0, imgW - 4.0, imgH - 4.0);
            const double rad = std::min(bounds.height() * 0.22, 22.0);
            const QStringList fontFamilies{QStringLiteral("Microsoft YaHei UI"),
                                           QStringLiteral("Segoe UI")};

            if (anim.templateKind == AnimationTemplate::lowerThird) {
                p.setPen(QPen(color(anim.accentColor, 0.40), 1.5));
                p.setBrush(bg);
                p.drawRoundedRect(bounds, rad, rad);

                const double railW = std::max(bounds.width() * 0.018, 5.0);
                const double railH = (bounds.height() - 18.0) * std::max(enter, 0.05);
                p.setPen(Qt::NoPen);
                p.setBrush(accent);
                p.drawRoundedRect(QRectF(bounds.x() + 14.0,
                                         bounds.center().y() - railH * 0.5, railW, railH),
                                  railW * 0.5, railW * 0.5);

                const double textX = bounds.x() + 26.0 + railW + (1.0 - enter) * 18.0;
                const double textW = std::max(bounds.right() - textX - 16.0, 20.0);
                QFont titleFont(fontFamilies);
                titleFont.setPointSizeF(std::clamp(bounds.height() * 0.30, 12.0, 64.0));
                titleFont.setWeight(QFont::Bold);
                p.setFont(titleFont);
                p.setPen(fg);
                const bool hasSub = !anim.subtitle.trimmed().isEmpty();
                const QRectF tRect(textX, bounds.y() + (hasSub ? bounds.height() * 0.14 : 0.0),
                                   textW, hasSub ? bounds.height() * 0.44 : bounds.height());
                p.drawText(tRect, Qt::AlignLeft | Qt::AlignVCenter, anim.title);
                if (hasSub) {
                    QFont subFont(fontFamilies);
                    subFont.setPointSizeF(std::clamp(bounds.height() * 0.19, 10.0, 40.0));
                    p.setFont(subFont);
                    p.setPen(subFg);
                    p.drawText(QRectF(textX, bounds.y() + bounds.height() * 0.56, textW,
                                      bounds.height() * 0.32),
                               Qt::AlignLeft | Qt::AlignVCenter, anim.subtitle);
                }
            } else if (anim.templateKind == AnimationTemplate::headline) {
                p.setPen(QPen(color(anim.accentColor, 0.55), 2.0));
                p.setBrush(bg);
                p.drawRoundedRect(bounds, rad, rad);

                const double barW = bounds.width() * 0.32 * enter;
                p.setPen(Qt::NoPen);
                p.setBrush(accent);
                p.drawRoundedRect(QRectF(bounds.center().x() - barW * 0.5,
                                         bounds.bottom() - 10.0, barW, 4.0),
                                  2.0, 2.0);

                const bool hasSub = !anim.subtitle.trimmed().isEmpty();
                QFont titleFont(fontFamilies);
                titleFont.setPointSizeF(std::clamp(bounds.height() * 0.34, 14.0, 72.0));
                titleFont.setWeight(QFont::Bold);
                p.setFont(titleFont);
                p.setPen(fg);
                p.drawText(QRectF(bounds.x() + 18.0,
                                  bounds.y() + (hasSub ? bounds.height() * 0.12 : 0.0),
                                  bounds.width() - 36.0,
                                  hasSub ? bounds.height() * 0.48 : bounds.height() - 10.0),
                           Qt::AlignCenter | Qt::TextWordWrap, anim.title);
                if (hasSub) {
                    QFont subFont(fontFamilies);
                    subFont.setPointSizeF(std::clamp(bounds.height() * 0.18, 10.0, 38.0));
                    p.setFont(subFont);
                    p.setPen(subFg);
                    p.drawText(QRectF(bounds.x() + 18.0, bounds.y() + bounds.height() * 0.58,
                                      bounds.width() - 36.0, bounds.height() * 0.28),
                               Qt::AlignCenter, anim.subtitle);
                }
            } else if (anim.templateKind == AnimationTemplate::calloutBadge) {
                const double pillRad = bounds.height() * 0.5;
                p.setPen(QPen(accent, 2.0));
                p.setBrush(bg);
                p.drawRoundedRect(bounds, pillRad, pillRad);

                const double dotR = bounds.height() * 0.17;
                const QPointF dotC(bounds.x() + bounds.height() * 0.5, bounds.center().y());
                const double pulse = double(qPulse) / 20.0;
                p.setPen(Qt::NoPen);
                p.setBrush(color(anim.accentColor, 0.25 + 0.25 * pulse));
                p.drawEllipse(dotC, dotR * (1.45 + 0.35 * pulse), dotR * (1.45 + 0.35 * pulse));
                p.setBrush(accent);
                p.drawEllipse(dotC, dotR, dotR);

                QFont titleFont(fontFamilies);
                titleFont.setPointSizeF(std::clamp(bounds.height() * 0.36, 12.0, 56.0));
                titleFont.setWeight(QFont::DemiBold);
                p.setFont(titleFont);
                p.setPen(fg);
                const double tx = bounds.x() + bounds.height() * 0.88;
                p.drawText(QRectF(tx, bounds.y(), std::max(bounds.right() - tx - 18.0, 16.0),
                                  bounds.height()),
                           Qt::AlignLeft | Qt::AlignVCenter, anim.title);
            } else if (anim.templateKind == AnimationTemplate::stepCounter) {
                p.setPen(QPen(color(anim.accentColor, 0.38), 1.5));
                p.setBrush(bg);
                p.drawRoundedRect(bounds, rad, rad);

                const double badgeSide = bounds.height() - 20.0;
                const QRectF badgeRect(bounds.x() + 12.0, bounds.y() + 10.0, badgeSide, badgeSide);
                p.setPen(Qt::NoPen);
                p.setBrush(accent);
                p.drawRoundedRect(badgeRect, badgeSide * 0.26, badgeSide * 0.26);

                QFont badgeFont(QStringLiteral("Consolas"));
                badgeFont.setPointSizeF(std::clamp(badgeSide * 0.42, 12.0, 54.0));
                badgeFont.setWeight(QFont::Bold);
                p.setFont(badgeFont);
                p.setPen(QColor(0x0B, 0x0F, 0x19));
                p.drawText(badgeRect, Qt::AlignCenter,
                           anim.badgeText.isEmpty() ? QStringLiteral("01") : anim.badgeText);

                const double tx = badgeRect.right() + 16.0;
                const double tw = std::max(bounds.right() - tx - 14.0, 20.0);
                const bool hasSub = !anim.subtitle.trimmed().isEmpty();
                QFont titleFont(fontFamilies);
                titleFont.setPointSizeF(std::clamp(bounds.height() * 0.28, 12.0, 58.0));
                titleFont.setWeight(QFont::Bold);
                p.setFont(titleFont);
                p.setPen(fg);
                p.drawText(QRectF(tx, bounds.y() + (hasSub ? bounds.height() * 0.14 : 0.0), tw,
                                  hasSub ? bounds.height() * 0.44 : bounds.height()),
                           Qt::AlignLeft | Qt::AlignVCenter, anim.title);
                if (hasSub) {
                    QFont subFont(fontFamilies);
                    subFont.setPointSizeF(std::clamp(bounds.height() * 0.18, 10.0, 38.0));
                    p.setFont(subFont);
                    p.setPen(subFg);
                    p.drawText(QRectF(tx, bounds.y() + bounds.height() * 0.56, tw,
                                      bounds.height() * 0.30),
                               Qt::AlignLeft | Qt::AlignVCenter, anim.subtitle);
                }
            } else {
                // quoteCard
                p.setPen(QPen(color(anim.accentColor, 0.35), 1.5));
                p.setBrush(bg);
                p.drawRoundedRect(bounds, rad, rad);

                QFont quoteFont(QStringLiteral("Georgia"));
                quoteFont.setPointSizeF(std::clamp(bounds.height() * 0.42, 18.0, 82.0));
                quoteFont.setWeight(QFont::Bold);
                p.setFont(quoteFont);
                p.setPen(accent);
                p.drawText(QRectF(bounds.x() + 14.0, bounds.y() + 4.0, 48.0, bounds.height() * 0.5),
                           Qt::AlignLeft | Qt::AlignTop, QStringLiteral("“"));

                const bool hasSub = !anim.subtitle.trimmed().isEmpty();
                QFont titleFont(fontFamilies);
                titleFont.setPointSizeF(std::clamp(bounds.height() * 0.22, 12.0, 50.0));
                titleFont.setWeight(QFont::DemiBold);
                p.setFont(titleFont);
                p.setPen(fg);
                p.drawText(QRectF(bounds.x() + 26.0, bounds.y() + bounds.height() * 0.22,
                                  bounds.width() - 52.0,
                                  hasSub ? bounds.height() * 0.48 : bounds.height() * 0.64),
                           Qt::AlignCenter | Qt::TextWordWrap, anim.title);
                if (hasSub) {
                    QFont subFont(fontFamilies);
                    subFont.setPointSizeF(std::clamp(bounds.height() * 0.14, 9.5, 32.0));
                    p.setFont(subFont);
                    p.setPen(subFg);
                    p.drawText(QRectF(bounds.x() + 26.0, bounds.y() + bounds.height() * 0.72,
                                      bounds.width() - 52.0, bounds.height() * 0.22),
                               Qt::AlignRight | Qt::AlignVCenter,
                               QStringLiteral("— ") + anim.subtitle);
                }
            }
        }
        CachedTexture entry{m_gpu.upload(raster), raster.width(), raster.height(), 0,
                            qint64(raster.width()) * raster.height() * 4, 0};
        evict(m_texts, m_textCost, 96, 24 * 1024 * 1024, entry.bytes);
        m_textCost += entry.bytes;
        found = m_texts.insert(key, entry);
    }
    found->used = ++m_tick;

    const double slideY = (1.0 - anim.enterProgress) * cardH * 0.22;
    const double scale = 0.94 + 0.06 * anim.enterProgress;
    const double w = found->width * scale;
    const double h = found->height * scale;
    const CompositionPoint center{canvas.x + canvas.width * anim.position.x,
                                  canvas.y + canvas.height * anim.position.y + slideY};
    GpuLayer placed = imageLayer(found->image, anim.opacity);
    placed.destination = {center.x - w * 0.5, center.y - h * 0.5, w, h};
    if (std::abs(anim.rotationRadians) > .0001)
        placed.canvasToLayer = rotation(center, -anim.rotationRadians);
    m_gpu.draw(target, placed);
}

void SharedFrameRenderer::renderKeyboardHint(GpuImage &target, const FrameKeyboardHintScene &hint,
                                             CompositionRect canvas, bool hasBottomSubtitle) {
    const double opacity = hint.effectiveOpacity();
    if (opacity <= .001 || canvas.width < 16 || canvas.height < 16)
        return;
    const double baseH = std::min(canvas.height * 0.074, canvas.width * 0.094);
    const int height = std::clamp(int(std::lround(baseH * hint.style.scale)), 14, 480);
    const int pose = hint.activity.isTyping() ? std::clamp(int(hint.typingPhase * 30.0), 0, 29) : 0;
    const int fillAlpha = std::clamp(int(std::lround(hint.style.backgroundOpacity * 255.0)), 0, 255);
    const QString title = hint.activity.displayTitle();
    const QString key = QStringLiteral("kbhint|%1|%2|%3|%4|%5")
                            .arg(hint.activity.isTyping() ? 1 : 0)
                            .arg(title)
                            .arg(height)
                            .arg(pose)
                            .arg(fillAlpha);
    auto found = m_texts.find(key);
    if (found == m_texts.end()) {
        const bool typing = hint.activity.isTyping();
        QFont font(QStringLiteral("Microsoft YaHei UI"));
        font.setPixelSize(std::max(10, int(std::lround(height * (typing ? 0.39 : 0.48)))));
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF fm(font);

        QStringList pieces;
        if (!typing && title.contains(QLatin1String(" + "))) {
            const int lastPlus = title.lastIndexOf(QLatin1String(" + "));
            pieces.push_back(title.left(lastPlus));
            pieces.push_back(title.mid(lastPlus + 3));
        } else {
            pieces.push_back(title);
        }
        const double gap = height * 0.38;
        const double inset = height * 0.44;
        const double iconSpace = typing ? height * 0.84 : 0.0;
        double contentW = iconSpace;
        for (const QString &piece : pieces)
            contentW += fm.horizontalAdvance(piece);
        if (pieces.size() > 1)
            contentW += gap;
        const int width = std::clamp(int(std::ceil(std::max(height * 1.52, contentW + 2.0 * inset))),
                                     height, 2048);

        QImage raster(width, height, QImage::Format_ARGB32_Premultiplied);
        raster.fill(Qt::transparent);
        QPainter p(&raster);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const double stroke = std::max(0.8, double(height) / 38.0);
        const QRectF plateRect(stroke * 0.5, stroke * 0.5, width - stroke, height - stroke);
        const double bgAlpha = double(fillAlpha) / 255.0;
        const double borderAlpha =
            0.48 * std::min(1.0, bgAlpha / KeyboardHintStyle::defaultBackgroundOpacity);
        p.setBrush(QColor(20, 25, 34, fillAlpha));
        p.setPen(QPen(QColor::fromRgbF(1.0, 1.0, 1.0, float(borderAlpha)), stroke));
        p.drawRoundedRect(plateRect, height * 0.5, height * 0.5);

        double x = (double(width) - contentW) * 0.5;
        if (typing) {
            p.save();
            const double iconW = height * 0.66;
            const double unit = double(height) / 24.0;
            p.translate(x + iconW * 0.5, double(height) * 0.5);
            p.scale(unit, unit);
            p.translate(9.0, 0.0);
            p.setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(-17.0, -5.5, 16.0, 11.0), 2.3, 2.3);
            const double phase = double(pose) / 30.0;
            p.setPen(Qt::NoPen);
            for (int idx = 0; idx < 4; ++idx) {
                const double kx = -14.1 + double(idx) * 3.4;
                const double wave = std::max(0.0, std::cos((phase - double(idx) / 5.0) * 6.2831853));
                const double press = wave * wave;
                const double r = 0.92 + 0.24 * press;
                p.setBrush(QColor::fromRgbF(1.0, 1.0, 1.0, float(0.59 + 0.41 * press)));
                p.drawEllipse(QPointF(kx, -2.18 + 1.45 * press), r, r);
            }
            const double space = std::max(0.0, std::cos((phase - 0.8) * 6.2831853));
            const double sy = 1.9 + 0.76 * space * space;
            p.setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(-13.0, sy), QPointF(-5.0, sy));
            p.restore();
            x += iconSpace;
        }
        p.setFont(font);
        for (int i = 0; i < pieces.size(); ++i) {
            if (i > 0) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor::fromRgbF(1.0, 1.0, 1.0, 0.33f));
                p.drawRect(QRectF(x + gap * 0.5 - stroke * 0.5, height * 0.225, stroke,
                                  height * 0.55));
                x += gap;
            }
            const double pieceW = fm.horizontalAdvance(pieces[i]);
            p.setPen(Qt::white);
            p.drawText(QRectF(x, 0.0, pieceW + 2.0, double(height)),
                       Qt::AlignLeft | Qt::AlignVCenter, pieces[i]);
            x += pieceW;
        }

        CachedTexture entry{m_gpu.upload(raster), raster.width(), raster.height(), 0,
                            qint64(raster.width()) * raster.height() * 4, 0};
        evict(m_texts, m_textCost, 96, 24 * 1024 * 1024, entry.bytes);
        m_textCost += entry.bytes;
        found = m_texts.insert(key, entry);
    }
    found->used = ++m_tick;

    const double offset = 1.0 - std::clamp(hint.visibility, 0.0, 1.0);
    const double scale = 1.0 - 0.06 * offset;
    const double w = found->width * scale;
    const double h = found->height * scale;
    const double right = canvas.x + canvas.width * hint.style.position.x;
    double bottom = canvas.y + canvas.height * hint.style.position.y;
    if (hasBottomSubtitle)
        bottom = std::max(canvas.y + h * 1.4, bottom - canvas.height * 0.12);
    const double originX = right - w + offset * (0.44 * h + w * 0.03);
    const double originY = bottom - h + 0.03 * h * offset;
    GpuLayer placed = imageLayer(found->image, opacity);
    placed.destination = {originX, originY, w, h};
    m_gpu.draw(target, placed);
}
} // namespace dogsc
